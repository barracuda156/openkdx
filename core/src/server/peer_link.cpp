#include "server/peer_link.hpp"

#include "link.hpp"

#include <algorithm>

namespace kdx {
namespace srv {
namespace {

constexpr std::uint32_t kWord0Tag = 0xa2030000u; // the wire bytes 03 a2 after two free ones
constexpr int kClockSkew = 1500;
constexpr std::size_t kOpenerMax = hs::kOpenerBase + 256;

std::uint32_t swap32(std::uint32_t v)
{
	return v >> 24 | (v >> 8 & 0xff00) | (v << 8 & 0xff0000) | v << 24;
}

int randomSkew()
{
	return static_cast<int>(randomWord() % (2 * kClockSkew + 1)) - kClockSkew;
}

} // namespace

PeerLink::PeerLink(KeyLookup lookup)
    : PeerLink(std::move(lookup), randomWord(), static_cast<std::uint16_t>(randomWord()),
               randomSkew(), randomWord(),
               randomWord() % static_cast<std::uint32_t>(hs::storyPosMax() + 1))
{
}

PeerLink::PeerLink(KeyLookup lookup, std::uint32_t seqBase, std::uint16_t word0High,
                   int clockSkew, std::uint32_t word2, std::size_t storyPos)
    : lookup_(std::move(lookup)), seq_(seqBase), word0High_(word0High), clockSkew_(clockSkew),
      storyPos_(storyPos)
{
	words_[2] = word2;
}

void PeerLink::consumeOutput(std::size_t n)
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

void PeerLink::refuse(std::string why)
{
	auto refusal = hs::buildRefusal(hs::kVersionServer);
	hs::scramble(refusal.data(), refusal.size(), ++seq_);
	out_.insert(out_.end(), refusal.begin(), refusal.end());
	state_ = State::Refused;
	error_ = std::move(why);
}

void PeerLink::onOpener()
{
	hs::unscramble(in_.data(), in_.size());
	const auto opener = hs::parseOpener(in_.data(), in_.size());
	if (!opener) {
		state_ = State::Failed;
		error_ = "an opener that cannot be read";
		return;
	}
	opener_ = *opener;
	key_ = lookup_(opener_);

	// The caller's first word carries a tag and its second a clock; the
	// original programs answer with the same tag and a clock close by.
	words_[0] = kWord0Tag | word0High_;
	words_[1] = swap32(swap32(opener_.words[1]) + static_cast<std::uint32_t>(clockSkew_));
	auto challenge = hs::buildChallenge(hs::kVersionServer, words_, storyPos_);
	hs::scramble(challenge.data(), challenge.size(), ++seq_);
	out_.insert(out_.end(), challenge.begin(), challenge.end());
	state_ = State::Token;
	want_ = hs::kTokenLen;
}

void PeerLink::onToken()
{
	hs::unscramble(in_.data(), in_.size());
	// A caller nobody knows is checked against some key all the same, so
	// that the answer takes as long as for one that is known.
	const MasterKey &key = key_ ? *key_ : kGuestKey;
	auto cipher = std::make_unique<Cipher>(key);
	const bool proved = in_[40] == hs::kSubtypeToken &&
	                    hs::checkToken(in_.data(), key, *cipher, words_, storyPos_) ==
	                        hs::TokenCheck::Ok;
	if (!key_) {
		refuse("nothing to let it in by");
		return;
	}
	if (!proved) {
		refuse("the wrong password");
		return;
	}
	cipher_ = std::move(cipher);
	decoder_ = std::make_unique<FrameDecoder>(*cipher_);
	auto accept = hs::buildToken(*key_, *cipher_, opener_.words, opener_.demand);
	++seq_;
	hs::scrambleToken(accept.data(), accept.size());
	out_.insert(out_.end(), accept.begin(), accept.end());
	state_ = State::Open;
}

void PeerLink::input(const std::uint8_t *data, std::size_t size, FrameSink &sink)
{
	while (size && (state_ == State::Opener || state_ == State::Token)) {
		const std::size_t take = std::min(want_ - in_.size(), size);
		in_.insert(in_.end(), data, data + take);
		data += take;
		size -= take;
		if (in_.size() < want_)
			return;
		if (state_ == State::Token) {
			onToken();
			in_.clear();
			continue;
		}
		if (in_.size() == hs::kOpenerBase) {
			const auto rest = hs::openerRestLen(in_.data());
			if (!rest || hs::kOpenerBase + *rest > kOpenerMax) {
				state_ = State::Failed;
				error_ = "not a KDX caller";
				return;
			}
			want_ = hs::kOpenerBase + *rest;
			if (*rest != 0)
				continue;
		}
		onOpener();
		in_.clear();
	}
	if (state_ != State::Open || size == 0)
		return;
	if (!decoder_->feed(data, size, sink) && state_ == State::Open) {
		state_ = State::Failed;
		if (error_.empty())
			error_ = "a stream that cannot be followed";
	}
}

void PeerLink::frame(std::uint32_t ref, std::uint32_t type, std::uint16_t counter,
                     const Bytes &payload)
{
	if (state_ != State::Open)
		return;
	FrameHeader header;
	header.ref = ref;
	header.type = type;
	header.counter = counter;
	const Bytes wire = encodeFrame(*cipher_, header, payload.data(), payload.size());
	out_.insert(out_.end(), wire.begin(), wire.end());
}

void PeerLink::reply(std::uint32_t ref, std::uint32_t type, const Bytes &payload)
{
	frame(ref, type, kReplyCounter, payload);
}

std::uint32_t PeerLink::push(std::uint32_t type, const Bytes &payload)
{
	const std::uint32_t ref = ++seq_;
	frame(ref, type, 0, payload);
	return ref;
}

void PeerLink::beginReply(std::uint32_t ref, std::uint32_t type, std::uint64_t length)
{
	if (state_ != State::Open)
		return;
	FrameHeader header;
	header.ref = ref;
	header.type = type;
	header.counter = kReplyCounter;
	header.length = static_cast<std::uint32_t>(length);
	std::uint8_t block[kFrameHeaderLen];
	encodeFrameHeader(*cipher_, header, block);
	out_.insert(out_.end(), block, block + sizeof block);
	body_ = std::make_unique<FrameBodyEncoder>(*cipher_, ref, length);
	plainLeft_ = round16(length) - length;
}

void PeerLink::addBody(const std::uint8_t *data, std::size_t size)
{
	if (body_ && state_ == State::Open)
		body_->add(data, size, out_);
}

void PeerLink::addPlainBody(const std::uint8_t *data, std::size_t size, bool last)
{
	if (state_ != State::Open)
		return;
	out_.insert(out_.end(), data, data + size);
	if (last) {
		out_.insert(out_.end(), static_cast<std::size_t>(plainLeft_), 0);
		plainLeft_ = 0;
	}
}

} // namespace srv
} // namespace kdx
