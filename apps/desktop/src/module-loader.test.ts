import { describe, expect, test } from "bun:test";
import { normalizeModulePath, resolveNotebookModules } from "./module-loader";

describe("notebook module loading", () => {
  test("normalizes relative paths and preserves absolute roots", () => {
    expect(normalizeModulePath("/work/notebooks/../lib/stats.abel")).toBe(
      "/work/lib/stats.abel",
    );
    expect(normalizeModulePath("C:\\work\\lib\\stats.abel")).toBe(
      "C:/work/lib/stats.abel",
    );
  });

  test("loads nested file imports once and skips the built-in math module", async () => {
    const files: Record<string, string> = {
      "/work/notebooks/stats.abel":
        'from "../shared/constants.abel" import value\nexport fn result() { return value }',
      "/work/shared/constants.abel": "export value = 42",
    };
    const reads: string[] = [];
    const modules = await resolveNotebookModules(
      ['from "./stats.abel" import result\nfrom "math" import sqrt'],
      "/work/notebooks/demo.abelnb",
      async (path) => {
        reads.push(path);
        if (!(path in files)) throw new Error(`missing test module: ${path}`);
        return files[path];
      },
    );
    expect(modules).toEqual(files);
    expect(reads.sort()).toEqual([
      "/work/notebooks/stats.abel",
      "/work/shared/constants.abel",
    ]);
  });
});
