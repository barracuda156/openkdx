#ifndef _FILE_OFFSET_BITS
#define _FILE_OFFSET_BITS 64
#endif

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
constexpr std::uint64_t kFrameMax = 0xFFFFFFFFu;
constexpr auto kOpenTimeout = std::chrono::seconds(30);
constexpr auto kIdleTimeout = std::chrono::seconds(60);
constexpr auto kProgressInterval = std::chrono::milliseconds(100);

std::string baseName(const std::string &file)
{
	const std::size_t slash = file.rfind('/');
	return slash == std::string::npos ? file : file.substr(slash + 1);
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
	if (total_ > kFrameMax) {
		finish(TransferState::Failed, "files of 4 GB and more cannot be sent yet");
		return;
	}
	emit(TransferState::Active);
}

Transfer::~Transfer()
{
	if (!finished_)
		finish(TransferState::Cancelled, "");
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
	channel_.reset();
	emit(state, error);
}

void Transfer::cancel()
{
	finish(TransferState::Cancelled, "");
}

void Transfer::fail(std::string why)
{
	finish(TransferState::Failed, std::move(why));
}

void Transfer::start(const Address &server, const MasterKey &key, std::uint32_t userId)
{
	if (finished_ || started_)
		return;
	started_ = true;
	step_ = Step::Opening;
	hs::OpenerSpec spec;
	spec.userId = userId;
	spec.demand = hs::kDemandTransfer;
	channel_ = std::make_unique<Channel>(std::vector<Address>{server}, key, spec);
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
	if (finished_)
		return;
	if (!channel_) {
		if (now - created_ > kOpenTimeout)
			fail("the server did not say how to open a transfer");
		return;
	}
	const auto quiet = now - channel_->lastActivity();
	if (channel_->status() != Channel::Status::Open) {
		if (quiet > kOpenTimeout)
			fail("the server did not answer");
	} else if (quiet > kIdleTimeout) {
		fail("the transfer stalled");
	}
}

// Everything that must not happen while the channel is calling into us.
void Transfer::afterIo()
{
	if (finished_)
		return;
	if (!sinkError_.empty()) {
		fail(sinkError_);
		return;
	}
	if (completeNow_) {
		complete();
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
		payload = proto::buildDownloadRequest(request_.remote, false);
		type = proto::op::kDownload;
	}
	if (!payload) {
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
	dataFrame_ = header.type == proto::op::kDownloadData && !request_.upload &&
	             step_ == Step::Data && header.length != 0;
	if (dataFrame_) {
		if (header.ref != replyRef_) {
			sinkError_ = "the server sent data for another transfer";
			return false;
		}
		if (header.length > total_ - done_) {
			sinkError_ = "the server sent more than the file it announced";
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
	if (!dataFrame_) {
		small_.insert(small_.end(), data, data + size);
		if (last)
			onControlFrame();
		return sinkError_.empty();
	}
	while (size) {
		const ssize_t n = write(file_, data, size);
		if (n == -1 && errno == EINTR)
			continue;
		if (n <= 0) {
			sinkError_ = std::string("cannot write the local file: ") + std::strerror(errno);
			return false;
		}
		data += n;
		size -= static_cast<std::size_t>(n);
		done_ += static_cast<std::uint64_t>(n);
	}
	if (done_ == total_)
		completeNow_ = true;
	else if (Clock::now() - lastEmit_ >= kProgressInterval)
		emit(TransferState::Active);
	return true;
}

void Transfer::onControlFrame()
{
	const View payload(small_);
	if (header_.type == proto::op::kError) {
		const auto reply = proto::parseError(payload);
		if (!reply)
			sinkError_ = "the server sent a malformed answer";
		else if (!reply->ok())
			sinkError_ = reply->message();
		return;
	}
	if (step_ == Step::AwaitReply && !request_.upload &&
	    header_.type == proto::op::kDownloadReply) {
		onDownloadReply();
		return;
	}
	if (step_ == Step::AwaitReply && request_.upload && header_.type == proto::op::kUploadReady) {
		onUploadReady();
		return;
	}
	if (step_ == Step::AwaitDone && header_.type == proto::op::kUploadDone) {
		completeNow_ = true;
		return;
	}
	// The empty frame that ends a download.
	if (step_ == Step::Data && header_.type == proto::op::kDownloadData)
		return;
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
	if (reply->size > kFrameMax) {
		sinkError_ = "files of 4 GB and more cannot be fetched yet";
		return;
	}
	total_ = reply->size;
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
	if (total_ == 0)
		completeNow_ = true;
	else
		emit(TransferState::Active);
}

void Transfer::onUploadReady()
{
	const auto held = proto::parseUploadReady(View(small_));
	if (!held) {
		sinkError_ = "the server sent a malformed answer";
		return;
	}
	const std::uint64_t offset = std::min(*held, total_);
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
		closeFile();
		if (std::rename(partFile_.c_str(), request_.localFile.c_str()) != 0) {
			fail(std::string("cannot write the local file: ") + std::strerror(errno));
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
