#!/usr/bin/env node
// Runs a test executable that was built with Emscripten in a headless Chrome or
// Chromium, shows what it prints, and returns its exit status.
//
// Usage: tools/run-in-browser.mjs <executable.js> [args...]
//
// The UNITTEST_* environment variables are passed on. CHROME says which browser to
// use, and TIMEOUT for how many seconds the tests may run (default 1800).
import { spawn } from "node:child_process";
import { createReadStream, existsSync, mkdtempSync, rmSync } from "node:fs";
import { createServer } from "node:http";
import { tmpdir } from "node:os";
import { basename, dirname, extname, join, resolve } from "node:path";

const [executable, ...args] = process.argv.slice(2);
if (!executable) {
    console.error("Usage: tools/run-in-browser.mjs <executable.js> [args...]");
    process.exit(2);
}

const chrome = [
    process.env.CHROME,
    "/usr/bin/google-chrome",
    "/usr/bin/chromium",
    "/usr/bin/chromium-browser",
    "/Applications/Google Chrome.app/Contents/MacOS/Google Chrome",
].find((path) => path && existsSync(path));
if (!chrome) {
    console.error("No Chrome or Chromium found. Set CHROME to its path.");
    process.exit(2);
}

// The tests keep the page busy for minutes, in which the browser completes none of
// the requests that run in the background. Hence the synchronous ones.
const page = `<!DOCTYPE html><meta charset="utf-8"><title>Tests</title><script>
    const send = (kind, text) => {
        const request = new XMLHttpRequest();
        request.open("POST", "/" + kind, false);
        request.send(String(text));
    };
    const fail = (what) => send("failed", what?.stack ?? what);
    addEventListener("error", (event) => fail(event.error ?? event.message));
    addEventListener("unhandledrejection", (event) => fail(event.reason));
    var Module = {
        arguments: ${JSON.stringify(args)},
        print: (line) => send("print", line),
        printErr: (line) => send("print", line),
        onExit: (status) => send("exit", status),
        onAbort: (what) => fail("aborted: " + what),
    };
</script><script src="/${encodeURIComponent(basename(executable))}"></script>`;

const types = { ".js": "text/javascript", ".wasm": "application/wasm" };
const directory = dirname(resolve(executable));
const profile = mkdtempSync(join(tmpdir(), "tessera-browser-"));
let browser;

function finish(status) {
    clearTimeout(timer);
    browser?.removeAllListeners("exit");
    browser?.once("exit", () => {
        try {
            rmSync(profile, { recursive: true, force: true });
        }
        catch {
            // The browser's other processes can still be writing there. It is a few
            // files in the temporary directory, and no reason to lose the result.
        }
        process.exit(status);
    });
    browser?.kill();
    setTimeout(() => browser?.kill("SIGKILL"), 5000);
}

function handle(kind, text) {
    if (kind === "exit") {
        finish(Number(text));
    }
    else if (kind === "failed") {
        console.log(`The page failed: ${text}`);
        finish(1);
    }
    else {
        console.log(text);
    }
}

const server = createServer((request, response) => {
    const url = new URL(request.url, "http://localhost");
    if (request.method === "POST") {
        const chunks = [];
        request.on("data", (chunk) => chunks.push(chunk));
        request.on("end", () => {
            response.writeHead(204).end();
            handle(url.pathname.slice(1), Buffer.concat(chunks).toString());
        });
        return;
    }
    if (url.pathname === "/") {
        response.writeHead(200, { "Content-Type": "text/html" }).end(page);
        return;
    }
    // basename() keeps requests inside the directory
    const file = join(directory, basename(decodeURIComponent(url.pathname)));
    createReadStream(file)
        .on("error", () => response.writeHead(404).end())
        .once("open", () => response.writeHead(200, { "Content-Type": types[extname(file)] ?? "application/octet-stream" }))
        .pipe(response);
});

const timer = setTimeout(() => {
    console.log("The tests did not finish in time");
    finish(1);
}, 1000 * (process.env.TIMEOUT ?? 1800));

server.listen(0, "127.0.0.1", () => {
    const settings = new URLSearchParams(Object.entries(process.env).filter(([name]) => name.startsWith("UNITTEST_")));
    browser = spawn(chrome, [
        "--headless=new", "--no-sandbox", "--disable-gpu", "--disable-dev-shm-usage", "--no-first-run",
        "--disable-hang-monitor", "--disable-component-update", "--disable-background-networking", `--user-data-dir=${profile}`,
        `http://127.0.0.1:${server.address().port}/?${settings}`,
    ], { stdio: "ignore" });
    browser.once("error", (error) => {
        console.error(String(error));
        process.exit(2);
    });
    browser.once("exit", () => {
        console.log("The browser stopped before the tests were done");
        process.exit(1);
    });
});
