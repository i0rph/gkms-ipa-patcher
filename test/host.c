// 원본과 패치본을 함께 불러와 결과를 비교한다. 표를 읽는 방식은 Localify의 어댑터와 같다.
#include <dlfcn.h>
#include <mach-o/dyld.h>
#include <mach-o/getsect.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef uint64_t (*fn)(uint64_t);
typedef struct { uint64_t target, original, slot; } entry;
static fn original;
static uint64_t replacement(uint64_t x) { return original(x) + 100000; }
static const char *names[] = {"far_adrp", "far_cmp", "far_cbz", "far_adr", "near_stp", "near_adrp", "near_adr", "near_cbz", "near_tbnz", "near_b", "near_pac"};
static const struct mach_header_64 *header(void *sym) { Dl_info i; return dladdr(sym, &i) ? i.dli_fbase : 0; }
#define FAIL(...) do { printf(__VA_ARGS__); return 1; } while (0)
int main(int argc, char **argv) {
  void *a = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL), *b = dlopen(argv[2], RTLD_NOW | RTLD_LOCAL);
  if (!a || !b) FAIL("dlopen: %s\n", dlerror());
  const struct mach_header_64 *h = header(dlsym(b, "far_adrp"));
  unsigned long size; uint8_t *d = getsegmentdata(h, "__GK_DATA", &size);
  if (!d || memcmp(d, "GKHOOK1", 8) || *(uint32_t *)(d + 8) != 1 || *(uint32_t *)(d + 12) != 11) FAIL("bad table\n");
  entry *e = (entry *)(d + 16);
  uint64_t base = (uint64_t)h;
  for (int i = 0; i < 11; i++) {
    fn plain = dlsym(a, names[i]), hooked = dlsym(b, names[i]);
    entry *m = 0;
    for (int k = 0; k < 11; k++) if (base + e[k].target == (uint64_t)hooked) m = &e[k];
    if (!m) FAIL("%s: no entry\n", names[i]);
    for (uint64_t x = 0; x < 12; x++) if (plain(x) != hooked(x)) FAIL("%s(%llu): unhooked %llu != %llu\n", names[i], x, hooked(x), plain(x));
    original = (fn)(base + m->original);
    *(fn *)(base + m->slot) = replacement;
    for (uint64_t x = 0; x < 12; x++) if (plain(x) + 100000 != hooked(x)) FAIL("%s(%llu): hooked %llu != %llu\n", names[i], x, hooked(x), plain(x) + 100000);
    *(fn *)(base + m->slot) = 0;
  }
  fn aspect = dlsym(b, "aspect");
  if (aspect(0) != 0x3fe38e3b || aspect(1) != 0x40166666) FAIL("aspect defaults\n");
  ((uint32_t *)(d + 0x2010))[0] = 0x40000000; ((uint32_t *)(d + 0x2010))[1] = 0x40400000;
  if (aspect(0) != 0x40000000 || aspect(1) != 0x40400000) FAIL("aspect override\n");
  printf("ok\n");
  return 0;
}
