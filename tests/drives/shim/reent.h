// Host stand-in for newlib's reentrancy struct: libntfs_ext's devoptab functions only set _errno.
#pragma once
struct _reent { int _errno; };
