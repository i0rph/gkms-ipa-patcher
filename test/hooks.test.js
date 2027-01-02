// 후킹을 심은 라이브러리를 실제로 불러와 실행한다(Apple Silicon Mac + Xcode 명령줄 도구 필요).
import assert from "node:assert/strict";
import { execFileSync, spawnSync } from "node:child_process";
import { mkdtempSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { dirname, join } from "node:path";
import { test } from "node:test";
import { fileURLToPath } from "node:url";
import { installHooks } from "../js/hooks.js";
import { MachO } from "../js/macho.js";
import { TWEAK_TARGETS } from "../js/tweaks.js";

const here = dirname(fileURLToPath(import.meta.url));
const canRun = process.platform === "darwin" && process.arch === "arm64" && spawnSync("clang", ["--version"]).status === 0;
const FIXTURE = ["-arch", "arm64", "-dynamiclib", "-nostdlib", "-lSystem", "-Wl,-headerpad,0x1000", join(here, "fixture.s"), "-o"];
const HOOKS = ["far_adrp", "far_cmp", "far_cbz", "far_adr", "near_stp", "near_adrp", "near_adr", "near_cbz", "near_tbnz", "near_b", "near_pac"];

test("후킹한 함수가 원래대로, 교체한 대로 모두 동작한다", { skip: !canRun && "Apple Silicon Mac에서만 실행" }, () => {
  const dir = mkdtempSync(join(tmpdir(), "gkms-hooks-"));
  try {
    const plain = join(dir, "plain.dylib"), hooked = join(dir, "hooked.dylib"), host = join(dir, "host");
    execFileSync("clang", [...FIXTURE, plain]);
    execFileSync("clang", ["-arch", "arm64", "-o", host, join(here, "host.c")]);
    const macho = new MachO(new Uint8Array(readFileSync(plain)));
    const { sites, tweaks, aspects, parts } = installHooks(macho, HOOKS.map(n => macho.symbol("_" + n)), {
      tweaks: [{ id: 3, addr: macho.symbol("_tweak_short") }, { id: 7, addr: macho.symbol("_tweak_near") }, { id: 9, addr: 0x74, plain: true },
        { id: 11, addr: macho.symbol("_aspect"), plain: true, aspect: true },
        ...["_caller", "_caller_twice", "_caller_jump"].map((n, i) => ({ id: 20 + i, addr: macho.symbol(n), call: macho.symbol("_tweak_near") }))],
    });
    assert.deepEqual(tweaks.map(t => t.id), [7, 9, 11, 20], "심을 수 없는 함수만 건너뛴다");
    assert.deepEqual(sites.map(s => s.size), HOOKS.map(n => (n.startsWith("far") ? 12 : 4)));
    assert.equal(aspects.length, 2);
    writeFileSync(hooked, Buffer.concat(parts));
    execFileSync("codesign", ["-f", "-s", "-", hooked], { stdio: "pipe" });
    const r = spawnSync(host, [plain, hooked], { encoding: "utf8" });
    assert.equal(r.stdout.trim(), "ok", `signal=${r.signal} ${r.stderr}`);
    assert.throws(() => installHooks(new MachO(new Uint8Array(readFileSync(hooked))), []), /이미 패치/);
  } finally {
    rmSync(dir, { recursive: true, force: true });
  }
});

test("라이브 전체 화면은 설정과 창 크기를 따르고, 가로로 긴 화면에서 팝업과 로고가 맞고 깜박이지 않는다", { skip: !canRun && "Apple Silicon Mac에서만 실행" }, () => {
  const dir = mkdtempSync(join(tmpdir(), "gkms-live-"));
  try {
    const plain = join(dir, "plain.dylib"), unity = join(dir, "UnityFramework"), host = join(dir, "host");
    execFileSync("clang", [...FIXTURE, plain]);
    execFileSync("clang", ["-arch", "arm64", "-fobjc-arc", "-Wall", "-Werror", "-framework", "Foundation", "-framework", "QuartzCore", "-o", host, join(here, "live.m")]);
    const id = name => TWEAK_TARGETS.findIndex(t => t.method === name);
    const install = extra => {
      const m = new MachO(new Uint8Array(readFileSync(plain))), at = (name, sym, more) => ({ id: id(name), addr: m.symbol(sym), ...more });
      return installHooks(m, [], { tweaks: [at("get_width", "_screen_width", { plain: true }), at("get_height", "_screen_height", { plain: true }),
        at("InitializeView", "_aspect", { aspect: true }), at("SetVLCameraAspectRatio", extra ?? "_aspect_camera", { aspect: true, plain: true })] });
    };
    const { tweaks, aspects, parts } = install();
    assert.deepEqual([tweaks.length, aspects.length], [4, 4]);
    writeFileSync(unity, Buffer.concat(parts));
    execFileSync("codesign", ["-f", "-s", "-", unity], { stdio: "pipe" });
    const r = spawnSync(host, [unity], { encoding: "utf8" });
    assert.equal(r.stdout.trim(), "ok", `signal=${r.signal} ${r.stderr}`);

    const other = install("_far_cmp"); // 화면비 상수가 없는, 모르는 코드
    assert.deepEqual([other.tweaks.map(t => t.id), other.aspects.length], [[id("get_width"), id("get_height")], 0], "이 기능만 빠진다");
  } finally {
    rmSync(dir, { recursive: true, force: true });
  }
});
