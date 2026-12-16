// 在背景跑 C++（WebAssembly），排行程的時候畫面才不會卡住。
// 網頁送 {id, fn, args} 過來，算完回 {id, result, trip}。

let Module;

// 資料檔（data.bin）是 tools/pack_web.py 包的：gzip 壓縮，
// 解開後是「一行 JSON（每個檔的路徑和大小）＋全部檔案的內容接在一起」
async function loadData() {
  const response = await fetch("data.bin");
  if (!response.ok) throw new Error("data.bin " + response.status);
  const total = Number(response.headers.get("Content-Length")) || 0;
  let got = 0;
  const counted = response.body.pipeThrough(new TransformStream({
    transform(chunk, out) {
      got += chunk.length;
      postMessage({ progress: total ? Math.min(1, got / total) : 0 });
      out.enqueue(chunk);
    }
  }));
  const bytes = new Uint8Array(await new Response(counted.pipeThrough(new DecompressionStream("gzip"))).arrayBuffer());
  const end = bytes.indexOf(10);
  const files = JSON.parse(new TextDecoder().decode(bytes.subarray(0, end)));
  let at = end + 1;
  for (const file of files) {
    Module.FS.mkdirTree(file.path.slice(0, file.path.lastIndexOf("/")));
    Module.FS.writeFile(file.path, bytes.subarray(at, at + file.size));
    at += file.size;
  }
  return files;
}

async function init() {
  if (typeof DecompressionStream === "undefined") throw new Error("old-browser");
  importScripts("ttp.js");
  Module = await createTtp();
  const files = await loadData();
  Module.FS.mkdirTree("/web");
  postMessage({ progress: 1 });
  if (Module.ccall("ttp_init", "number", [], []) !== 1) throw new Error("init");
  for (const file of files) Module.FS.unlink(file.path);   // 讀進 C++ 了，檔案可以丟掉，省記憶體
}

const ready = init();
ready.then(() => postMessage({ ready: true }), error => postMessage({ failed: String(error.message || error) }));

onmessage = async event => {
  const { id, fn, args } = event.data;
  try {
    await ready;
    const types = args.map(x => typeof x === "number" ? "number" : "string");
    const text = Module.ccall(fn, fn === "ttp_discard" ? null : "string", types, args);
    const result = text ? JSON.parse(text) : null;
    // 排好了：行程在 C++ 寫的 trip_data.js 裡，內容是「const TRIP = {…};」
    const trip = result && result.ok ? new Function(Module.FS.readFile("/web/trip_data.js", { encoding: "utf8" }) + "\nreturn TRIP;")() : null;
    postMessage({ id, result, trip });
  } catch (error) {
    postMessage({ id, error: String(error.message || error) });
  }
};
