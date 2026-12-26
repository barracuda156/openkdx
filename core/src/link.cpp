#include "link.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>

namespace kdx {

void randomBytes(std::uint8_t *out, std::size_t size)
{
	std::size_t got = 0;
	if (std::FILE *f = std::fopen("/dev/urandom", "rb")) {
		got = std::fread(out, 1, size, f);
		std::fclose(f);
	}
	if (got == size)
		return;
	// No random device: the clock has to do. These values hide nothing.
	std::uint64_t x = static_cast<std::uint64_t>(
	    std::chrono::steady_clock::now().time_since_epoch().count());
	for (; got < size; got++) {
		x = x * 6364136223846793005ULL + 1442695040888963407ULL;
		out[got] = static_cast<std::uint8_t>(x >> 56);
	}
}

std::uint32_t randomWord()
{
	std::uint8_t b[4];
	randomBytes(b, sizeof b);
	return loadBe32(b);
}

namespace {

hs::Words randomWords()
{
	return {randomWord(), randomWord(), randomWord()};
}

} // namespace

Link::Link(const MasterKey &key, const hs::OpenerSpec &spec)
    : Link(key, spec, randomWord(), randomWords())
{
}

Link::Link(const MasterKey &key, const hs::OpenerSpec &spec, std::uint32_t seqBase,
           const hs::Words &words)
    : key_(key), cipher_(key), spec_(spec), words_(words), seq_(seqBase), decoder_(cipher_)
{
	start();
}

void Link::fail(Failure why, std::string message)
{
	state_ = State::Failed;
	failure_ = why;
	error_ = std::move(message);
}

void Link::consumeOutput(std::size_t n)
{
	outOff_ += n;
	if (outOff_ == out_.size()) {
		out_.clear();
		outOff_ = 0;
	} else if (outOff_ >= 256 * 1024) {
		out_.erase(out_.begin(), out_.begin() + static_cast<std::ptrdiff_t>(outOff_));
		outOff_ = 0;
	}
}

void Link::start()
{
	Bytes opener = hs::buildOpener(spec_, words_);
	if (opener.empty()) {
		fail(Failure::BadLogin, "a login name has 3 to 31 bytes");
		return;
	}
	hs::scramble(opener.data(), opener.size(), ++seq_);
	out_.insert(out_.end(), opener.begin(), opener.end());
}

void Link::onChallenge()
{
	hs::unscramble(in_.data(), hs::kChallengeLen);
	const auto challenge = hs::parseChallenge(in_.data(), hs::kChallengeLen);
	if (!challenge) {
		fail(Failure::NotKdx, "the other end is not a KDX server");
		return;
	}
	if (challenge->storyPos > hs::storyPosMax()) {
		fail(Failure::NotKdx, "the server asked for a proof that cannot be given");
		return;
	}
	auto token = hs::buildToken(key_, cipher_, challenge->words, challenge->storyPos);
	// A token keeps its first word, but still uses up a sequence number.
	++seq_;
	hs::scrambleToken(token.data(), token.size());
	out_.insert(out_.end(), token.begin(), token.end());
	challenged_ = true;
}

void Link::onAccept()
{
	hs::unscramble(in_.data(), hs::kTokenLen);
	if (in_[40] != hs::kSubtypeToken) {
		fail(Failure::Refused, "the server refused the login");
		return;
	}
	if (hs::checkToken(in_.data(), key_, cipher_, words_, spec_.demand) != hs::TokenCheck::Ok) {
		fail(Failure::Unproved, "the server did not prove that it knows the password");
		return;
	}
	state_ = State::Open;
}

void Link::input(const std::uint8_t *data, std::size_t size, FrameSink &sink)
{
	while (size && state_ == State::Handshake) {
		const std::size_t want = challenged_ ? hs::kTokenLen : hs::kChallengeLen;
		const std::size_t take = std::min(want - in_.size(), size);
		in_.insert(in_.end(), data, data + take);
		data += take;
		size -= take;
		if (in_.size() < want)
			return;
		if (challenged_)
			onAccept();
		else
			onChallenge();
		in_.clear();
	}
	if (state_ != State::Open || size == 0)
		return;
	if (!decoder_.feed(data, size, sink) && state_ != State::Failed)
		fail(Failure::Stream, "the server sent something that is not KDX");
}

std::uint32_t Link::send(std::uint32_t type, const std::uint8_t *payload, std::size_t size)
{
	FrameHeader header;
	header.ref = ++seq_;
	header.type = type;
	const Bytes frame = encodeFrame(cipher_, header, payload, size);
	out_.insert(out_.end(), frame.begin(), frame.end());
	return header.ref;
}

std::uint32_t Link::beginFrame(std::uint32_t type, std::uint64_t length)
{
	FrameHeader header;
	header.ref = ++seq_;
	header.type = type;
	header.length = static_cast<std::uint32_t>(length);
	std::uint8_t block[kFrameHeaderLen];
	encodeFrameHeader(cipher_, header, block);
	out_.insert(out_.end(), block, block + sizeof block);
	body_ = std::make_unique<FrameBodyEncoder>(cipher_, header.ref, length);
	return header.ref;
}

void Link::addBody(const std::uint8_t *data, std::size_t size)
{
	if (body_)
		body_->add(data, size, out_);
}

} // namespace kdx
