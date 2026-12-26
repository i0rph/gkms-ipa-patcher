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

const here = dirname(fileURLToPath(import.meta.url));
const canRun = process.platform === "darwin" && process.arch === "arm64" && spawnSync("clang", ["--version"]).status === 0;
const HOOKS = ["far_adrp", "far_cmp", "far_cbz", "far_adr", "near_stp", "near_adrp", "near_adr", "near_cbz", "near_tbnz", "near_b", "near_pac"];

test("후킹한 함수가 원래대로, 교체한 대로 모두 동작한다", { skip: !canRun && "Apple Silicon Mac에서만 실행" }, () => {
  const dir = mkdtempSync(join(tmpdir(), "gkms-hooks-"));
  try {
    const plain = join(dir, "plain.dylib"), hooked = join(dir, "hooked.dylib"), host = join(dir, "host");
    execFileSync("clang", ["-arch", "arm64", "-dynamiclib", "-nostdlib", "-lSystem", "-Wl,-headerpad,0x1000", "-o", plain, join(here, "fixture.s")]);
    execFileSync("clang", ["-arch", "arm64", "-o", host, join(here, "host.c")]);
    const macho = new MachO(new Uint8Array(readFileSync(plain)));
    const { sites, aspects, parts } = installHooks(macho, HOOKS.map(n => macho.symbol("_" + n)), { aspectTargets: [macho.symbol("_aspect")] });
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
