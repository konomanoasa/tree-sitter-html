import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import { join } from "node:path";
import { test } from "node:test";
import {
  assertMetadata,
  checkMetadata,
  configuration as config,
  root,
  run,
} from "./support/build.js";

test("package metadata identifies the same HTML grammar and release", {
  skip: !checkMetadata,
}, () => {
  const read = (path) => readFileSync(join(root, path), "utf8");
  const pkg = JSON.parse(read("package.json"));
  const lock = JSON.parse(read("package-lock.json"));
  assert.equal(config.grammars[0].name, "html");
  assert.equal(config.grammars[0].scope, "text.html");
  assert.equal(config.grammars[0].highlights, "queries/highlights.scm");
  assert.equal(pkg.name, "@konomanoasa/tree-sitter-html");
  assertMetadata(
    pkg.version,
    pkg.description,
    pkg.license,
    pkg.repository.replace(/^git[+]/, "").replace(/[.]git$/, ""),
  );
  assert.equal(lock.packages[""].name, pkg.name);
  assert.equal(lock.packages[""].version, pkg.version);
  assert.deepEqual(config.bindings, {
    c: false,
    go: false,
    node: true,
    python: true,
    rust: true,
    swift: false,
  });
  assert.deepEqual(config.grammars[0]["file-types"], ["html", "htm"]);
});

test("regeneration reproduces the committed ABI parser and public node metadata", {
  skip: !checkMetadata,
}, () => {
  run(process.execPath, ["scripts/check-generated.js"]);
});
