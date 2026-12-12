const DEFAULT_BASE_URL = "/wasm/";

/**
 * Load the Emscripten module produced by the package build.
 * The generated files are copied to the docs site's public/wasm directory
 * during the docs preparation step.
 */
export async function createAbelRuntime({
  baseUrl = DEFAULT_BASE_URL,
  moduleLoader,
} = {}) {
  const normalizedBase = baseUrl.endsWith("/") ? baseUrl : `${baseUrl}/`;
  const moduleUrl = `${normalizedBase}abel.js`;
  const wasmUrl = `${normalizedBase}abel.wasm`;
  const response = await fetch(moduleUrl);
  if (!response.ok) {
    throw new Error(`could not fetch ${moduleUrl} (${response.status})`);
  }

  // Keep this import outside Vite's static dependency graph. The generated
  // ESM file lives in `public/wasm` and must be fetched by the browser as-is.
  const loadModule = moduleLoader ?? new Function("url", "return import(url);");
  const module = await loadModule(moduleUrl);
  const factory = module.default ?? module;
  return factory({
    locateFile: (file) =>
      file.endsWith(".wasm") ? wasmUrl : `${normalizedBase}${file}`,
  });
}

export async function run(source, options) {
  const runtime = await createAbelRuntime(options);
  return runtime.run(source);
}

export async function runNotebook(
  sources,
  modules = {},
  sourcePath = "untitled.abelnb",
  options,
) {
  if (
    !Array.isArray(sources) ||
    sources.some((source) => typeof source !== "string")
  ) {
    throw new TypeError("runNotebook sources must be an array of strings");
  }
  if (!modules || typeof modules !== "object" || Array.isArray(modules)) {
    throw new TypeError(
      "runNotebook modules must be an object of path/source strings",
    );
  }
  for (const [path, source] of Object.entries(modules)) {
    if (typeof path !== "string" || typeof source !== "string") {
      throw new TypeError(
        "runNotebook module paths and sources must be strings",
      );
    }
  }
  if (typeof sourcePath !== "string") {
    throw new TypeError(
      `runNotebook sourcePath must be a string (received ${typeof sourcePath})`,
    );
  }
  const runtime = await createAbelRuntime(options);
  const apiVersion = runtime.moduleApiVersion?.();
  if (apiVersion !== 1) {
    throw new Error(
      `Incompatible Abel WASM runtime API (expected 1, received ${apiVersion ?? "unknown"}); rebuild with make wasm and restart make desktop`,
    );
  }
  const entries = Object.entries(modules);
  const cells = runtime.runNotebook({
    sources,
    modulePaths: entries.map(([path]) => path),
    moduleSources: entries.map(([, source]) => source),
    sourcePath,
  });
  return Array.from(cells, (cell) => ({
    ok: cell.ok,
    output: cell.output,
    value: cell.value,
    error: cell.error,
  }));
}
