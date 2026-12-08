/*
 * A runtime piece the PowerPC build for Mac OS X 10.3 needs and the system does
 * not have (linked into the PowerPC binary by build-legacy-mac.sh).
 *
 * The PowerPC crt1.o checks a GCC 3 hook, __darwin_gcc3_preregister_frame_info,
 * and calls it if it is non-zero. In this toolchain it is a zero-filled common
 * symbol, which the linker may put far from the startup code, beyond the reach of
 * its branch. A zero word in __DATA,__data sits close by and is skipped just the
 * same.
 */
__attribute__((section("__DATA,__data"))) int __darwin_gcc3_preregister_frame_info = 0;
