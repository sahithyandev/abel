export const normalizeModulePath = (path: string) => {
  const absolute = path.startsWith("/") || /^[A-Za-z]:[\\/]/.test(path);
  const drive = /^[A-Za-z]:/.exec(path)?.[0] ?? "";
  const parts = path
    .replace(/\\/g, "/")
    .replace(/^[A-Za-z]:/, "")
    .split("/");
  const normalized: string[] = [];
  for (const part of parts) {
    if (!part || part === ".") continue;
    if (
      part === ".." &&
      normalized.length &&
      normalized[normalized.length - 1] !== ".."
    )
      normalized.pop();
    else if (part !== ".." || !absolute) normalized.push(part);
  }
  return `${drive}${absolute ? "/" : ""}${normalized.join("/")}`;
};

export async function resolveNotebookModules(
  sources: string[],
  notebookPath: string,
  readModule: (path: string) => Promise<string>,
) {
  const modules: Record<string, string> = {};
  const pending = sources.flatMap((source) =>
    [...source.matchAll(/\bfrom\s+"([^"]+)"\s+import\b/g)].map((match) => ({
      imported: match[1],
      importer: notebookPath,
    })),
  );
  while (pending.length) {
    const { imported, importer } = pending.pop()!;
    if (imported === "math") continue;
    const directory = importer.replace(/[\\/][^\\/]*$/, "") || ".";
    const path = normalizeModulePath(`${directory}/${imported}`);
    if (modules[path] !== undefined) continue;
    const source = await readModule(path);
    modules[path] = source;
    pending.push(
      ...[...source.matchAll(/\bfrom\s+"([^"]+)"\s+import\b/g)].map(
        (match) => ({
          imported: match[1],
          importer: path,
        }),
      ),
    );
  }
  return modules;
}
