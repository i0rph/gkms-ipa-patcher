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
  // GKMacFix가 읽는 표. 심을 수 없는 함수는 빠지고, 알려만 주는 값은 그대로 적힌다.
  struct { uint64_t id, site, original, slot; } *t = (void *)(d + 0x3010);
  fn tweak = dlsym(b, "tweak_near"), shortOne = dlsym(b, "tweak_short");
  if (memcmp(d + 0x3000, "GKTWK1\0", 8) || *(uint32_t *)(d + 0x3008) != 4) FAIL("bad tweak table\n");
  if (t[1].id != 9 || t[1].original != 0x74 || t[1].slot) FAIL("bad plain entry\n");
  if (t->id != 7 || base + t->site != (uint64_t)tweak) FAIL("bad tweak entry\n");
  if (tweak(0) != 62 || tweak(5) != 66 || shortOne(9) != 9) FAIL("unhooked tweak\n");
  original = (fn)(base + t->original);
  *(fn *)(base + t->slot) = replacement;
  if (tweak(0) != 100062 || tweak(5) != 100066) FAIL("hooked tweak\n");
  // 부르는 한 곳만 바꾼 것. 다른 곳에서 부르는 같은 함수는 그대로다.
  *(fn *)(base + t->slot) = 0;
  fn caller = dlsym(b, "caller"), twice = dlsym(b, "caller_twice"), jumped = dlsym(b, "caller_jump");
  if (t[3].id != 20 || base + t[3].original != (uint64_t)tweak) FAIL("bad call entry\n");
  if (caller(5) != 73 || twice(0) != 123 || jumped(0) != 1 || jumped(1) != 69) FAIL("unhooked call\n");
  original = (fn)(base + t[3].original);
  *(fn *)(base + t[3].slot) = replacement;
  if (caller(5) != 100073 || twice(0) != 123 || jumped(1) != 69 || tweak(7) != 68) FAIL("hooked call\n");
  // 라이브 화면비. 다른 이름이면 Localify의 어댑터가 값을 바꾸지 않는다.
  if (memcmp(d + 0x2000, "GKLIVE1", 8)) FAIL("bad live table\n");
  fn aspect = dlsym(b, "aspect");
  if (aspect(0) != 0x3fe38e3b || aspect(1) != 0x40166666) FAIL("aspect defaults\n");
  ((uint32_t *)(d + 0x2010))[0] = 0x40000000; ((uint32_t *)(d + 0x2010))[1] = 0x40400000;
  if (aspect(0) != 0x40000000 || aspect(1) != 0x40400000) FAIL("aspect override\n");
  printf("ok\n");
  return 0;
}
