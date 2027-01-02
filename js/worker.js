// 무거운 처리를 화면과 분리한다. 작업마다 새로 띄우고 끝나면 종료해 메모리를 바로 돌려준다.
import { GuidedError } from "./errors.js";
import { loadPack } from "./pack.js";
import { assertConvertible, convert, inspect } from "./patch.js";

const jobs = {
  async inspect({ file }) {
    const ipa = await inspect(file);
    assertConvertible(ipa);
    return { kind: ipa.kind, version: ipa.version, hasFix: ipa.hasFix, hasExtras: ipa.hasExtras };
  },
  convert: ({ file, extras }) => convert(file, { loadPack, extras, log: (text, cls) => postMessage({ log: { text, cls } }) }),
};

onmessage = async ({ data }) => {
  try {
    postMessage({ done: await jobs[data.job](data) });
  } catch (err) {
    const text = err?.message || String(err);
    postMessage({ error: err instanceof GuidedError ? text : `${data.job === "inspect" ? "IPA를 확인하지 못했습니다. " : ""}새로고침해도 안 되면 다른 IPA를 선택하세요.\n${text}` });
  }
};
