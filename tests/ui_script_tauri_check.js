// Перевіряє, що вбудований у holos-server UI-скрипт компілюється у Tauri
// webview, де до парсингу сторінки Tauri визначає глобальні isTauri /
// __TAURI_INTERNALS__ / __TAURI__ як non-configurable властивості window.
// Глобальний const/let з таким самим імʼям спричиняє SyntaxError і ламає весь
// UI (порожній список голосів, не перемикаються вкладки) — регресія v0.8.11.
const fs = require("fs");
const path = require("path");
const vm = require("vm");

const sourcePath = path.resolve(__dirname, "..", "server", "src", "main.cpp");
const source = fs.readFileSync(sourcePath, "utf8");
const match = source.match(/<script>([\s\S]*?)<\/script>/);
if (!match) {
  console.error("UI script not found in " + sourcePath);
  process.exit(1);
}
const script = match[1];

const context = vm.createContext({});
for (const [name, value] of [
  ["isTauri", true],
  ["__TAURI_INTERNALS__", { invoke() {} }],
  ["__TAURI__", {}],
]) {
  Object.defineProperty(context, name, { value, writable: false, configurable: false });
}

try {
  new vm.Script(script, { filename: "server-ui-inline.js" });
} catch (err) {
  console.error("UI script failed to compile under Tauri globals: " + err.name + ": " + err.message);
  process.exit(1);
}
console.log("UI script compiles under Tauri-injected globals");
