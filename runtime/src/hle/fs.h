#pragma once
// Host-side save file flush hook (call before std::_Exit or ControlArchive commit).

namespace hle::fs {

// Flushes all open host save/extdata/sdmc file streams safely without taking the kernel lock.
void flush_all();

} // namespace hle::fs
