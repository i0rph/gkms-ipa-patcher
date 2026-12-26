// 무거운 처리를 화면과 분리한다. 작업마다 새로 띄우고 끝나면 종료해 메모리를 바로 돌려준다.
import { loadPack } from "./pack.js";
import { assertConvertible, convert, inspect } from "./patch.js";

const jobs = {
  async inspect({ file }) {
    const ipa = await inspect(file);
    assertConvertible(ipa);
    return { kind: ipa.kind, version: ipa.version };
  },
  convert: ({ file, options }) => convert(file, { ...options, loadPack, log: (text, cls) => postMessage({ log: { text, cls } }) }),
};

onmessage = async ({ data }) => {
  try {
    postMessage({ done: await jobs[data.job](data) });
  } catch (err) {
    postMessage({ error: err?.message || String(err) });
  }
};
