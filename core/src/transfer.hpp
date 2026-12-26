#pragma once

#include "channel.hpp"

#include <kdx/event_queue.hpp>

#include <memory>

namespace kdx {

// One download or upload. Each runs on a connection of its own, keyed with
// what the server handed over at login, and carries one file.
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
	bool started() const { return started_; }
	bool finished() const { return finished_; }
	bool succeeded() const { return succeeded_; }

	// Opens the connection. Until then the transfer waits for the server's key.
	void start(const Address &server, const MasterKey &key, std::uint32_t userId);
	void cancel();
	void fail(std::string why);

	int fd() const { return channel_ ? channel_->fd() : -1; }
	bool wantsWrite() const { return channel_ && channel_->wantsWrite(); }
	void onReadable();
	void onWritable();
	void onTick(Clock::time_point now);

private:
	enum class Step { Waiting, Opening, AwaitReply, Data, AwaitDone };

	bool frameHeader(const FrameHeader &header) override;
	bool frameBody(const std::uint8_t *data, std::size_t size, bool last) override;

	void afterIo();
	void onOpen();
	void onControlFrame();
	void onDownloadReply();
	void onUploadReady();
	void pumpUpload();
	void complete();
	void finish(TransferState state, std::string error);
	void emit(TransferState state, const std::string &error = std::string());
	void closeFile();

	Request request_;
	EventQueue &events_;
	std::unique_ptr<Channel> channel_;
	Step step_ = Step::Waiting;
	bool started_ = false;
	bool finished_ = false;
	bool succeeded_ = false;
	bool completeNow_ = false;
	bool partCreated_ = false;

	std::string name_;
	std::string partFile_;
	int file_ = -1;
	std::uint64_t total_ = 0;
	std::uint64_t done_ = 0;
	std::uint64_t fileLeft_ = 0; // upload: bytes not yet read from the file
	std::int64_t modified_ = 0;  // Unix time of the file
	std::uint32_t replyRef_ = 0;

	FrameHeader header_;
	bool dataFrame_ = false;
	Bytes small_; // a frame that is not file data
	std::string sinkError_;
	Clock::time_point created_ = Clock::now();
	Clock::time_point lastEmit_{};
	Bytes buffer_;
};

} // namespace kdx
