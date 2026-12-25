/* WindClone — minimal C++ landing pad for freestanding user programs.
 *
 * WindClone userland has no libc and no libstdc++. This header only names the
 * two things a C++ program has to call before it can use exceptions: the
 * runtime entry that registers the image's `.eh_frame` with the unwinder.
 * Everything else in the C++ runtime (operator new/delete, __cxa_* hooks, the
 * terminate path) is glued in by the linker from runtime.cpp.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_CXX_RUNTIME_HPP
#define WINDCLONE_CXX_RUNTIME_HPP

namespace wcxx {

/* Register the program's unwind tables. Call once at the top of _start,
 * before the first function that can throw or catch is entered. */
void init();

} // namespace wcxx

#endif
