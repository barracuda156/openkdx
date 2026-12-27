#include "server/accounts_wire.hpp"

#include <algorithm>

namespace kdx {
namespace srv {
namespace acct {
namespace {

void pad(Writer &w)
{
	w.zeros(round4(w.size()) - w.size());
}

std::uint8_t len8(const std::string &s)
{
	return static_cast<std::uint8_t>(s.size());
}

} // namespace

std::optional<Record> parseRecord(View payload)
{
	if (!payload.has(0, kRecordHead))
		return std::nullopt;
	const std::uint8_t *p = payload.data();
	const std::size_t lengths[4] = {p[0x7a], p[0x7b], p[0x7c], p[0x7d]};
	if (!payload.has(kRecordHead, lengths[0] + lengths[1] + lengths[2] + lengths[3]))
		return std::nullopt;

	Record r;
	std::copy(p, p + kPrivLen, r.values.begin());
	std::copy(p + 0x10, p + 0x10 + kPrivLen, r.mask.begin());
	std::copy(p + 0x20, p + 0x20 + r.key.size(), r.key.begin());
	r.classId = p[0x76];
	const std::uint8_t *s = p + kRecordHead;
	r.login = wireText(s, lengths[0]);
	s += lengths[0];
	r.realName = capText(wireText(s, lengths[1]));
	s += lengths[1];
	r.comments = capText(wireText(s, lengths[2]));
	s += lengths[2];
	r.fourth = wireText(s, lengths[3]);
	return r;
}

Bytes buildRecord(const Record &record)
{
	const std::string login = capText(record.login);
	const std::string realName = capText(record.realName);
	const std::string comments = capText(record.comments);
	const std::string fourth = capText(record.fourth);
	Writer w(kRecordHead);
	w.setRaw(0x00, record.values.data(), kPrivLen);
	w.setRaw(0x10, record.mask.data(), kPrivLen);
	w.setRaw(0x20, record.key.data(), record.key.size());
	w.setU8(0x76, record.classId);
	w.setU8(0x7a, len8(login));
	w.setU8(0x7b, len8(realName));
	w.setU8(0x7c, len8(comments));
	w.setU8(0x7d, len8(fourth));
	w.str(login);
	w.str(realName);
	w.str(comments);
	w.str(fourth);
	return w.take();
}

std::optional<ClassChange> parseSetClass(View payload)
{
	if (!payload.has(0, kClassInfoHead))
		return std::nullopt;
	const std::uint8_t *p = payload.data();
	const std::size_t nameLength = p[0x34];
	if (!payload.has(kClassInfoHead, nameLength))
		return std::nullopt;
	ClassChange c;
	std::copy(p, p + kPrivLen, c.bits.begin());
	c.id = p[0x30];
	c.name = capText(wireText(p + kClassInfoHead, nameLength));
	return c;
}

Bytes buildSetClass(const ClassChange &change, const std::string &by)
{
	const std::string name = capText(change.name);
	const std::string second = capText(by);
	Writer w(kClassInfoHead);
	w.setRaw(0x00, change.bits.data(), kPrivLen);
	w.setU8(0x30, change.id);
	w.setU8(0x34, len8(name));
	w.setU8(0x35, len8(second));
	w.str(name);
	w.str(second);
	pad(w);
	return w.take();
}

Bytes buildClassInfo(const Accounts::Class &c)
{
	const std::string name = capText(c.name);
	const std::string by = capText(c.modifiedBy);
	Writer w(kClassInfoHead);
	w.setRaw(0x00, c.bits.data(), kPrivLen);
	w.setU64(0x10, c.modified);
	w.setU8(0x30, c.id);
	if (c.id == 0)
		w.setU8(0x31, 0xff);
	w.setU8(0x34, len8(name));
	w.setU8(0x36, len8(by));
	w.str(name);
	w.str(by);
	pad(w);
	return w.take();
}

Bytes buildClassList(const std::vector<Accounts::Class> &classes)
{
	Writer w;
	w.u32(static_cast<std::uint32_t>(classes.size()));
	for (const Accounts::Class &c : classes) {
		const std::string name = capText(c.name);
		const std::size_t at = w.size();
		w.zeros(kClassListHead);
		w.setRaw(at, c.bits.data(), kPrivLen);
		w.setU64(at + 0x10, c.modified);
		w.setU8(at + 0x28, c.id);
		if (c.id == 0)
			w.setU8(at + 0x29, 0xff);
		if (c.id == 1)
			w.setU8(at + 0x2b, 0xff);
		w.setU8(at + 0x2c, len8(name));
		w.str(name);
		pad(w);
	}
	return w.take();
}

Bytes buildAccountInfo(const Accounts::Entry &entry)
{
	const Account &a = entry.account;
	const Accounts::Details &d = entry.details;
	const std::string login = capText(a.login);
	const std::string realName = capText(a.realName);
	const std::string comments = capText(d.comments);
	const std::string by = capText(d.modifiedBy);
	const MasterKey shown = shownKey(a.key);
	Writer w(kRecordHead);
	w.setRaw(0x00, a.values.data(), kPrivLen);
	w.setRaw(0x10, a.mask.data(), kPrivLen);
	w.setRaw(0x20, shown.data(), shown.size());
	w.setU64(0x40, d.created);
	w.setU64(0x48, d.modified);
	w.setU64(0x50, d.lastLogin);
	w.setU8(0x76, a.classId);
	w.setU8(0x7a, len8(login));
	w.setU8(0x7b, len8(realName));
	w.setU8(0x7c, len8(comments));
	w.setU8(0x7d, len8(by));
	w.str(login);
	w.str(realName);
	w.str(comments);
	w.str(by);
	pad(w);
	return w.take();
}

Bytes buildAccountList(const std::vector<Accounts::Entry> &entries)
{
	Writer w;
	w.u32(static_cast<std::uint32_t>(entries.size()));
	for (const Accounts::Entry &e : entries) {
		const std::string login = capText(e.account.login);
		const std::string realName = capText(e.account.realName);
		const std::size_t at = w.size();
		w.zeros(kListHead);
		w.setU64(at, e.details.modified);
		w.setU64(at + 0x08, e.details.lastLogin);
		w.setU32(at + 0x18, overrideIndicator(e.account.values, e.account.mask));
		w.setU8(at + 0x20, e.account.classId);
		if (e.account.classId == 0)
			w.setU8(at + 0x21, 0xff);
		w.setU8(at + 0x24, len8(login));
		w.setU8(at + 0x25, len8(realName));
		w.str(login);
		w.str(realName);
		pad(w);
	}
	return w.take();
}

std::uint32_t overrideIndicator(const PrivBits &values, const PrivBits &mask)
{
	std::uint32_t flags = 0;
	for (std::size_t i = 0; i < kPrivLen; i++) {
		if (values[i] & mask[i])
			flags |= 1;
		if (mask[i] & ~values[i])
			flags |= 2;
	}
	return flags;
}

MasterKey shownKey(const MasterKey &stored)
{
	MasterKey shown{};
	if (stored != kGuestKey)
		shown[0] = 1;
	return shown;
}

} // namespace acct
} // namespace srv
} // namespace kdx
