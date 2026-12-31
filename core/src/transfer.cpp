#include "transfer.hpp"

#include "files.hpp"
#include "messages.hpp"

#include <kdx/client.hpp>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>

namespace kdx {
namespace {

constexpr std::size_t kFileChunk = 64 * 1024;
constexpr std::size_t kSendWindow = 256 * 1024;
constexpr std::uint32_t kControlFrameMax = 4096;
constexpr auto kOpenTimeout = std::chrono::seconds(30);
constexpr auto kReuseTimeout = std::chrono::seconds(15);
constexpr auto kIdleTimeout = std::chrono::seconds(60);
constexpr auto kForkGrace = std::chrono::seconds(3);
constexpr auto kProgressInterval = std::chrono::milliseconds(100);

std::string baseName(const std::string &file)
{
	const std::size_t slash = file.rfind('/');
	return slash == std::string::npos ? file : file.substr(slash + 1);
}

#ifdef __APPLE__
constexpr bool kHasForks = true;
#else
constexpr bool kHasForks = false;
#endif

int openFork(const std::string &file)
{
	return open((file + "/..namedfork/rsrc").c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0666);
}

bool writeAll(int file, const std::uint8_t *data, std::size_t size)
{
	while (size) {
		const ssize_t n = write(file, data, size);
		if (n == -1 && errno == EINTR)
			continue;
		if (n <= 0)
			return false;
		data += n;
		size -= static_cast<std::size_t>(n);
	}
	return true;
}

// How a server may word that it serves one transfer for each connection.
bool oneRequestOnly(const proto::ErrorReply &reply)
{
	return reply.major == 1 && (reply.minor == 3 || reply.minor == 4);
}

} // namespace

Transfer::Transfer(const Request &request, EventQueue &events)
    : request_(request), events_(events)
{
	if (!request_.upload) {
		if (request_.remote.empty()) {
			finish(TransferState::Failed, "no file was named");
			return;
		}
		name_ = displayName(request_.remote.back());
		partFile_ = request_.localFile + ".part";
		emit(TransferState::Active);
		return;
	}
	name_ = baseName(request_.localFile);
	file_ = open(request_.localFile.c_str(), O_RDONLY);
	struct stat st;
	if (file_ == -1 || fstat(file_, &st) == -1) {
		finish(TransferState::Failed,
		       std::string("cannot open the local file: ") + std::strerror(errno));
		return;
	}
	fcntl(file_, F_SETFD, FD_CLOEXEC);
	if (!S_ISREG(st.st_mode)) {
		finish(TransferState::Failed, "the local path is not a file");
		return;
	}
	total_ = static_cast<std::uint64_t>(st.st_size);
	modified_ = static_cast<std::int64_t>(st.st_mtime);
	if (total_ > kFrameLengthMax) {
		finish(TransferState::Failed, "the file is too large for the protocol");
		return;
	}
	emit(TransferState::Active);
}

Transfer::~Transfer()
{
	cancel();
}

void Transfer::emit(TransferState state, const std::string &error)
{
	TransferProgress p;
	p.id = request_.id;
	p.name = name_;
	p.done = done_;
	p.total = total_;
	p.upload = request_.upload;
	p.state = state;
	p.waiting = state == TransferState::Active && !channel_;
	p.error = error;
	events_.push(std::move(p));
	lastEmit_ = Clock::now();
}

void Transfer::closeFile()
{
	if (file_ != -1) {
		close(file_);
		file_ = -1;
	}
	if (forkFile_ != -1) {
		close(forkFile_);
		forkFile_ = -1;
	}
}

void Transfer::finish(TransferState state, std::string error)
{
	if (finished_)
		return;
	finished_ = true;
	succeeded_ = state == TransferState::Done;
	closeFile();
	if (partCreated_ && !succeeded_)
		unlink(partFile_.c_str());
	if (!lineGood_)
		channel_.reset();
	emit(state, error);
}

std::unique_ptr<Channel> Transfer::takeChannel()
{
	const bool usable = finished_ && channel_ && channel_->status() == Channel::Status::Open &&
	                    !channel_->link().midFrame();
	return usable ? std::move(channel_) : nullptr;
}

void Transfer::cancel()
{
	if (finished_)
		return;
	if (step_ == Step::Fork)
		complete();
	else
		finish(TransferState::Cancelled, "");
}

void Transfer::fail(std::string why)
{
	if (finished_)
		return;
	if (step_ == Step::Fork)
		complete();
	else
		finish(TransferState::Failed, std::move(why));
}

void Transfer::start(std::unique_ptr<Channel> channel, bool reused)
{
	if (finished_ || channel_)
		return;
	channel_ = std::move(channel);
	reused_ = reused;
	step_ = Step::Opening;
	emit(TransferState::Active);
	afterIo();
}

void Transfer::onReadable()
{
	if (!channel_)
		return;
	channel_->onReadable(*this);
	afterIo();
}

void Transfer::onWritable()
{
	if (!channel_)
		return;
	channel_->onWritable();
	afterIo();
}

void Transfer::onTick(Clock::time_point now)
{
	if (finished_ || !channel_)
		return;
	channel_->onTick(now);
	if (channel_->status() == Channel::Status::Failed) {
		afterIo();
		return;
	}
	const auto quiet = now - channel_->lastActivity();
	if (channel_->status() != Channel::Status::Open) {
		if (quiet > kOpenTimeout)
			fail("the server did not answer");
	} else if (step_ == Step::Fork) {
		if (forkSize_ == 0 ? quiet > kForkGrace : quiet > kIdleTimeout)
			complete();
	} else if (quiet > kReuseTimeout && leaveDeadLine()) {
		return;
	} else if (quiet > kIdleTimeout) {
		fail("the transfer stalled");
	}
}

// Everything that must not happen while the channel is calling into us.
void Transfer::afterIo()
{
	if (finished_)
		return;
	if (completeNow_) {
		complete();
		return;
	}
	const bool broken = !sinkError_.empty() || channel_->status() == Channel::Status::Failed;
	if (broken && leaveDeadLine())
		return;
	if (!sinkError_.empty()) {
		fail(sinkError_);
		return;
	}
	switch (channel_->status()) {
	case Channel::Status::Failed:
		if (channel_->linkFailure() == Link::Failure::Refused)
			fail("the server refused the transfer connection");
		else
			fail(channel_->error());
		return;
	case Channel::Status::Open:
		if (step_ == Step::Opening)
			onOpen();
		break;
	case Channel::Status::Connecting:
	case Channel::Status::Handshake:
		return;
	}
	if (finished_)
		return;
	if (request_.upload && step_ == Step::Data)
		pumpUpload();
}

bool Transfer::leaveDeadLine()
{
	if (!reused_ || answered_ || step_ != Step::AwaitReply)
		return false;
	sinkError_.clear();
	channel_.reset();
	step_ = Step::Waiting;
	return true;
}

void Transfer::onOpen()
{
	std::optional<Bytes> payload;
	std::uint32_t type;
	if (request_.upload) {
		proto::UploadRequest up;
		up.folder = request_.remote;
		up.name = name_;
		up.size = total_;
		up.created = up.modified = unixSecondsToKdx(modified_);
		payload = proto::buildUploadRequest(up);
		type = proto::op::kUpload;
	} else {
		payload = proto::buildDownloadRequest(request_.remote, false, kHasForks);
		type = proto::op::kDownload;
	}
	if (!payload) {
		lineGood_ = true;
		fail("the name is too long for the protocol");
		return;
	}
	channel_->link().send(type, *payload);
	step_ = Step::AwaitReply;
}

bool Transfer::frameHeader(const FrameHeader &header)
{
	header_ = header;
	small_.clear();
	body_ = Body::Control;
	if (step_ == Step::Fork) {
		if (header.type == proto::op::kDownloadData && header.length <= forkSize_) {
			body_ = Body::Fork;
			return true;
		}
		completeNow_ = true;
		return false;
	}
	if (header.type == proto::op::kDownloadData && !request_.upload && step_ == Step::Data) {
		body_ = Body::Data;
		if (header.ref != replyRef_) {
			sinkError_ = "the server sent data for another transfer";
			return false;
		}
		if (header.length > total_ - done_) {
			sinkError_ = "the server sent more than the file it announced";
			return false;
		}
		if (header.length == 0 && done_ != total_) {
			sinkError_ = "the server sent less than the file it announced";
			return false;
		}
		return true;
	}
	if (header.length > kControlFrameMax) {
		sinkError_ = "the server sent an unexpected message (type " +
		             std::to_string(header.type) + ")";
		return false;
	}
	return true;
}

bool Transfer::frameBody(const std::uint8_t *data, std::size_t size, bool last)
{
	switch (body_) {
	case Body::Control:
		small_.insert(small_.end(), data, data + size);
		if (last)
			onControlFrame();
		return sinkError_.empty() || lineGood_;
	case Body::Data:
		if (!writeAll(file_, data, size)) {
			sinkError_ = std::string("cannot write the local file: ") + std::strerror(errno);
			return false;
		}
		done_ += size;
		if (last && done_ == total_)
			onDataEnd();
		else if (Clock::now() - lastEmit_ >= kProgressInterval)
			emit(TransferState::Active);
		return true;
	case Body::Fork:
		if (forkFile_ != -1 && !writeAll(forkFile_, data, size))
			dropFork();
		forkDone_ += size;
		if (last) {
			lineGood_ = true;
			completeNow_ = true;
		}
		return true;
	}
	return false;
}

// The resource fork follows in a frame of its own, empty if there is none.
void Transfer::onDataEnd()
{
	step_ = Step::Fork;
	emit(TransferState::Active);
	if (!kHasForks || forkSize_ == 0)
		return;
	forkFile_ = openFork(partFile_);
	if (forkFile_ != -1)
		fcntl(forkFile_, F_SETFD, FD_CLOEXEC);
}

void Transfer::dropFork()
{
	const int cut = ftruncate(forkFile_, 0);
	static_cast<void>(cut); // nothing more to be done about it
	close(forkFile_);
	forkFile_ = -1;
}

void Transfer::onControlFrame()
{
	const View payload(small_);
	if (header_.type == proto::op::kError) {
		const auto reply = proto::parseError(payload);
		if (!reply)
			sinkError_ = "the server sent a malformed answer";
		else if (!reply->ok()) {
			sinkError_ = reply->message();
			answered_ = !oneRequestOnly(*reply);
			lineGood_ = answered_ && step_ == Step::AwaitReply;
		}
		return;
	}
	if (step_ == Step::AwaitReply && !request_.upload &&
	    header_.type == proto::op::kDownloadReply) {
		answered_ = true;
		onDownloadReply();
		return;
	}
	if (step_ == Step::AwaitReply && request_.upload && header_.type == proto::op::kUploadReady) {
		answered_ = true;
		onUploadReady();
		return;
	}
	if (step_ == Step::AwaitDone && header_.type == proto::op::kUploadDone) {
		lineGood_ = true;
		completeNow_ = true;
		return;
	}
	sinkError_ = "the server sent an unexpected message (type " + std::to_string(header_.type) +
	             ")";
}

void Transfer::onDownloadReply()
{
	const auto reply = proto::parseDownloadReply(View(small_));
	if (!reply) {
		sinkError_ = "the server sent a malformed answer";
		return;
	}
	if (reply->size > kFrameLengthMax || reply->forkSize > kFrameLengthMax) {
		sinkError_ = "the server sent a malformed answer";
		return;
	}
	total_ = reply->size;
	forkSize_ = reply->forkSize;
	modified_ = kdxToUnixSeconds(reply->modified);
	replyRef_ = header_.ref;
	file_ = open(partFile_.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0666);
	if (file_ == -1) {
		sinkError_ = std::string("cannot create the local file: ") + std::strerror(errno);
		return;
	}
	fcntl(file_, F_SETFD, FD_CLOEXEC);
	partCreated_ = true;
	step_ = Step::Data;
	emit(TransferState::Active);
}

void Transfer::onUploadReady()
{
	const auto held = proto::parseUploadReady(View(small_));
	if (!held) {
		sinkError_ = "the server sent a malformed answer";
		return;
	}
	if (*held > total_) {
		sinkError_ = "the server holds a longer unfinished file of this name; delete " + name_ +
		             ".prt there first";
		return;
	}
	// Both sides go on from a whole unit, unless nothing is missing.
	const std::uint64_t offset = *held == total_ ? total_ : *held - *held % proto::kResumeUnit;
	if (lseek(file_, static_cast<off_t>(offset), SEEK_SET) == -1) {
		sinkError_ = std::string("cannot read the local file: ") + std::strerror(errno);
		return;
	}
	done_ = offset;
	fileLeft_ = total_ - offset;
	// One data frame even when nothing is left to send: without it the
	// original server never confirms the upload.
	channel_->link().beginFrame(proto::op::kUploadData, fileLeft_);
	step_ = Step::Data;
}

// Keeps a bounded amount of the file queued on the link, then ends the run
// with a second, empty data frame.
void Transfer::pumpUpload()
{
	Link &link = channel_->link();
	if (buffer_.empty())
		buffer_.resize(kFileChunk);
	while (fileLeft_ != 0 && link.outputSize() < kSendWindow) {
		const std::size_t want =
		    static_cast<std::size_t>(std::min<std::uint64_t>(buffer_.size(), fileLeft_));
		const ssize_t n = read(file_, buffer_.data(), want);
		if (n == -1 && errno == EINTR)
			continue;
		if (n <= 0) {
			fail(n == 0 ? std::string("the local file became shorter while it was sent")
			            : std::string("cannot read the local file: ") + std::strerror(errno));
			return;
		}
		link.addBody(buffer_.data(), static_cast<std::size_t>(n));
		fileLeft_ -= static_cast<std::uint64_t>(n);
		done_ += static_cast<std::uint64_t>(n);
		if (Clock::now() - lastEmit_ >= kProgressInterval)
			emit(TransferState::Active);
	}
	if (fileLeft_ == 0) {
		link.send(proto::op::kUploadData, nullptr, 0);
		step_ = Step::AwaitDone;
	}
}

void Transfer::complete()
{
	if (!request_.upload) {
		if (forkFile_ != -1 && forkDone_ != forkSize_)
			dropFork();
		closeFile();
		if (std::rename(partFile_.c_str(), request_.localFile.c_str()) != 0) {
			finish(TransferState::Failed,
			       std::string("cannot write the local file: ") + std::strerror(errno));
			return;
		}
		partCreated_ = false;
		if (modified_ > 0) {
			timeval times[2];
			gettimeofday(&times[0], nullptr);
			times[1].tv_sec = static_cast<time_t>(modified_);
			times[1].tv_usec = 0;
			utimes(request_.localFile.c_str(), times);
		}
	}
	done_ = total_;
	finish(TransferState::Done, "");
}

} // namespace kdx
