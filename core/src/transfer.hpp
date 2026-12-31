#pragma once

#include "channel.hpp"

#include <kdx/event_queue.hpp>

#include <memory>

namespace kdx {

// One download or upload of one file. The owner gives it a connection and gets
// that back at the end if the server would take another request on it.
class Transfer : private FrameSink {
public:
	struct Request {
		std::uint32_t id = 0;
		bool upload = false;
		Path remote;           // the file to fetch, or the folder to send into
		std::string localFile; // where it goes, or where it comes from
	};

	Transfer(const Request &request, EventQueue &events);
	~Transfer() override;

	std::uint32_t id() const { return request_.id; }
	const Request &request() const { return request_; }
	bool started() const { return channel_ != nullptr; }
	bool finished() const { return finished_; }
	bool succeeded() const { return succeeded_; }
	Clock::time_point created() const { return created_; }

	// The connection may still be opening. If one that served an earlier
	// transfer turns out to be dead, started() is false again.
	void start(std::unique_ptr<Channel> channel, bool reused);
	// After the end; null when the connection is of no further use.
	std::unique_ptr<Channel> takeChannel();
	void cancel();
	void fail(std::string why);

	int fd() const { return channel_ ? channel_->fd() : -1; }
	bool wantsWrite() const { return channel_ && channel_->wantsWrite(); }
	void onReadable();
	void onWritable();
	void onTick(Clock::time_point now);

private:
	enum class Step {
		Waiting,
		Opening,
		AwaitReply,
		Data,
		Fork, // the file is here, the frame with its resource fork is not
		AwaitDone,
	};

	bool frameHeader(const FrameHeader &header) override;
	bool frameBody(const std::uint8_t *data, std::size_t size, bool last) override;

	void afterIo();
	void onOpen();
	void onControlFrame();
	void onDownloadReply();
	void onUploadReady();
	void pumpUpload();
	void onDataEnd();
	// The file is worth keeping without it.
	void dropFork();
	// A connection that served an earlier transfer and fails before this one
	// is answered says nothing about this one.
	bool leaveDeadLine();
	void complete();
	void finish(TransferState state, std::string error);
	void emit(TransferState state, const std::string &error = std::string());
	void closeFile();

	Request request_;
	EventQueue &events_;
	std::unique_ptr<Channel> channel_;
	Step step_ = Step::Waiting;
	bool reused_ = false;
	bool answered_ = false;
	bool finished_ = false;
	bool succeeded_ = false;
	bool completeNow_ = false;
	bool partCreated_ = false;
	bool lineGood_ = false; // the connection is between two requests

	std::string name_;
	std::string partFile_;
	int file_ = -1;
	int forkFile_ = -1;
	std::uint64_t forkSize_ = 0;
	std::uint64_t forkDone_ = 0;
	std::uint64_t total_ = 0;
	std::uint64_t done_ = 0;
	std::uint64_t fileLeft_ = 0; // upload: bytes not yet read from the file
	std::int64_t modified_ = 0;  // Unix time of the file
	std::uint32_t replyRef_ = 0;

	FrameHeader header_;
	enum class Body { Control, Data, Fork };
	Body body_ = Body::Control;
	Bytes small_; // a frame that is not file data
	std::string sinkError_;
	std::string refusal_;
	Clock::time_point created_ = Clock::now();
	Clock::time_point lastEmit_{};
	Bytes buffer_;
};

} // namespace kdx
