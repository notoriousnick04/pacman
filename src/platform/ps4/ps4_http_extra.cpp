// libSceHttp exports these, but the OpenOrbis header declares them
// incompletely (no parameters), so they are declared properly here - in a
// translation unit that does not include orbis/Http.h - and linked against
// the toolchain stub.
#include <cstddef>
#include <cstdint>

extern "C" int32_t sceHttpSetResponseHeaderMaxSize(int32_t id, size_t size);
extern "C" int32_t sceHttpSetRecvTimeOut(int32_t id, uint32_t usec);
extern "C" int32_t sceHttpSetAutoRedirect(int32_t id, int32_t enable);

int32_t pacman_set_response_header_max_size(int32_t id, size_t size) {
  return sceHttpSetResponseHeaderMaxSize(id, size);
}

int32_t pacman_set_recv_timeout(int32_t id, uint32_t usec) {
  return sceHttpSetRecvTimeOut(id, usec);
}

int32_t pacman_set_auto_redirect(int32_t id, int32_t enable) {
  return sceHttpSetAutoRedirect(id, enable);
}
