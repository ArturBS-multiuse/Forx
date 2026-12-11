#pragma once

/*
 * ABI boundary for the Windows x86-64 target.
 *
 * Forx-generated code retains its System V x86-64 internal calling convention.
 * The Windows CRT, Win32 APIs, and MinGW C libraries keep the Microsoft x64 ABI.
 * Functions crossing between the two worlds are explicitly annotated.
 */
#if defined(_WIN32) && (defined(__GNUC__) || defined(__clang__))
#define FORX_SYSV __attribute__((sysv_abi))
#else
#define FORX_SYSV
#endif
