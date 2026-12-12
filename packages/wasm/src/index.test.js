import { describe, expect, test } from "bun:test";
import { createAbelRuntime, runNotebook } from "./index.js";

describe("WASM runtime loader", () => {
  test("normalizes the base URL and locates the wasm binary", async () => {
    const requested = [];
    globalThis.fetch = async (url) => {
      requested.push(url);
      return { ok: true };
    };
    const runtime = await createAbelRuntime({
      baseUrl: "/assets/wasm",
      moduleLoader: async (url) => ({
        default: (options) => ({ options }),
      }),
    });
    expect(requested).toEqual(["/assets/wasm/abel.js"]);
    expect(runtime.options.locateFile("abel.wasm")).toBe(
      "/assets/wasm/abel.wasm",
    );
    expect(runtime.options.locateFile("helper.js")).toBe(
      "/assets/wasm/helper.js",
    );
  });

  test("reports a failed runtime fetch", async () => {
    globalThis.fetch = async () => ({ ok: false, status: 503 });
    await expect(createAbelRuntime({ baseUrl: "/wasm/" })).rejects.toThrow(
      "could not fetch /wasm/abel.js (503)",
    );
  });

  test("passes notebook data as one request object to WASM", async () => {
    globalThis.fetch = async () => ({ ok: true });
    let invocation;
    await runNotebook(
      ['from "./stats.abel" import mean'],
      { "/work/stats.abel": "export fn mean(x) { return x }" },
      "/work/main.abelnb",
      {
        baseUrl: "/wasm/",
        moduleLoader: async () => ({
          default: () => ({
            moduleApiVersion: () => 1,
            runNotebook: (request) => {
              invocation = request;
              return [];
            },
          }),
        }),
      },
    );
    expect(invocation).toEqual({
      sources: ['from "./stats.abel" import mean'],
      modulePaths: ["/work/stats.abel"],
      moduleSources: ["export fn mean(x) { return x }"],
      sourcePath: "/work/main.abelnb",
    });
  });

  test("reports when a stale WASM artifact is loaded", async () => {
    globalThis.fetch = async () => ({ ok: true });
    await expect(
      runNotebook([], {}, "/work/main.abelnb", {
        baseUrl: "/wasm/",
        moduleLoader: async () => ({
          default: () => ({ moduleApiVersion: () => 0 }),
        }),
      }),
    ).rejects.toThrow(
      "Incompatible Abel WASM runtime API (expected 1, received 0)",
    );
  });
});
