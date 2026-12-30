// Pure, host-testable half of the process-control backend.
//
// Everything here is free of PS5 SDK dependencies (no ps5/kernel.h, no ptrace),
// so it compiles with the host cc and is unit-tested in tests/. It holds the
// lookup table the SDK glue (proc_backend_sdk.c) consumes: the symbol-name mapping.

#include "gtavmenu/proc_backend.h"

int gtav_proc_symbol_name(GtavProcSym sym, const char** lib_out, const char** sym_out) {
  const char* lib;
  const char* name;
  // Lib basenames carry the on-console module suffix: kernel_dynlib_handle() matches
  // the trailing path component exactly (the char before it must be '/'), so a bare
  // "libkernel" never matches "/.../libkernel.sprx". The SDK backend also tries the
  // libkernel_web/_sys variants at resolve time.
  switch (sym) {
    case GTAV_PROC_SYM_SCE_PAD_READ_STATE:
      lib = "libScePad.sprx";
      name = "scePadReadState";
      break;
    case GTAV_PROC_SYM_LOAD_START_MODULE:
      lib = "libkernel.sprx";
      name = "sceKernelLoadStartModule";
      break;
    case GTAV_PROC_SYM_DLSYM:
      lib = "libkernel.sprx";
      name = "sceKernelDlsym";
      break;
    case GTAV_PROC_SYM_MMAP:
      lib = "libkernel.sprx";
      name = "mmap";
      break;
    case GTAV_PROC_SYM_PTHREAD_CREATE:
      lib = "libkernel.sprx";
      name = "scePthreadCreate";
      break;
    default:
      return -1;
  }
  if (lib_out != NULL) {
    *lib_out = lib;
  }
  if (sym_out != NULL) {
    *sym_out = name;
  }
  return 0;
}
