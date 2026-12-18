// Payload entry point. The worker is loaded into GoldHEN's process by the
// binloader, so it must not run crt1's process-startup path, and it must
// never return into (or exit) the host process.

extern "C" int worker_main();

extern "C" void _start() {
  worker_main();
  for (;;) {
    // Park: returning or exiting could terminate the host process.
    __asm__ volatile("nop");
  }
}
