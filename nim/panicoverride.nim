## Required by Nim when compiling with --os:standalone (system.nim includes
## this file late so users may override the runtime's panic handlers).
## With --mm:none there is no GC/other runtime machinery; these two procs
## only exist to satisfy the compile-time contract. The sample ships no
## user-facing panics.

proc rawoutput*(s: string) {.used.} =
  discard

proc panic*(msg: string) {.used.} =
  discard