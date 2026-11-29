import assert from "node:assert/strict";
import { mkdtempSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { test } from "node:test";
import { buildParser, runTreeSitter } from "../scripts/tree-sitter.js";
import { createParser } from "./support/parser.js";

test("UTF-8 byte ranges retain a leading BOM, CRLF, and distinct malformed bytes", () => {
  const directory = mkdtempSync(join(tmpdir(), "html-cst-"));
  try {
    const library = join(
      directory,
      process.platform === "win32" ? "html.dll" : "html.so",
    );
    buildParser(library);
    const file = join(directory, "input.html");
    writeFileSync(
      file,
      Buffer.concat([
        Buffer.from("\uFEFF<!doctype html>\r\n<p>é"),
        Buffer.from([255, 0]),
        Buffer.from("B</p>"),
      ]),
    );
    const result = runTreeSitter([
      "parse",
      "--encoding",
      "utf8",
      "--cst",
      "--lib-path",
      library,
      "--lang-name",
      "html",
      file,
    ]);
    assert.ifError(result.error);
    assert.equal(result.status, 0, result.stderr);
    assert.match(result.stdout, /^0:3 +. 1:12 +document$/m);
    assert.match(result.stdout, /^0:18 +. 1:0 +text$/m);
    assert.match(result.stdout, /^1:3 +. 1:5 +text `é`$/m);
    assert.match(result.stdout, /^1:5 +. 1:6 +invalid_encoding /m);
    assert.match(result.stdout, /^1:6 +. 1:7 +unexpected_null_character /m);
    assert.match(result.stdout, /^1:7 +. 1:8 +text `B`$/m);
  } finally {
    rmSync(directory, { recursive: true, force: true });
  }
});

test("the document element exposes a start tag only when html is explicit", () => {
  const parser = createParser();
  const explicit = parser.parse("<html><p>x</p></html>").rootNode;
  const implied = parser.parse("<p>x</p>").rootNode;
  const html = explicit.childForFieldName("document_element");
  assert.equal(html?.type, "element");
  const start = html.childForFieldName("start_tag");
  assert.equal(start?.type, "start_tag");
  assert.equal(start.text, "<html>");
  const impliedHtml = implied.childForFieldName("document_element");
  assert.equal(impliedHtml?.type, "implied_html");
  assert.equal(impliedHtml.childForFieldName("start_tag"), null);
});

test("field lookup returns the first direct child that owns the field", () => {
  const fields = [
    "document_element",
    "head",
    "body",
    "start_tag",
    "end_tag",
    "name",
    "value",
    "issue",
    "digits",
    "target",
    "data",
    "public_identifier",
    "system_identifier",
  ];
  for (const source of [
    '<!doctype html><html><head><title>&#;</title></head><body><img a=""A=x / b></body></html>',
    "<!doctype html><table><div/><tr><td><svg><desc><br></desc></svg></table>",
    '<?xml?><!doctype html PUBLIC "id" "system"><p>a</q v=1>z',
    "<!doctype html><!--x<!--y--><div><b></b>",
  ]) {
    const root = createParser().parse(source).rootNode;
    assert.ok(!root.hasError, source);
    const parents = [root];
    for (const parent of parents) {
      const children = parent.children;
      for (const field of fields) {
        const expected = children.find(
          (_, index) => parent.fieldNameForChild(index) === field,
        );
        assert.equal(
          parent.childForFieldName(field)?.id,
          expected?.id,
          `${parent.type}.${field} in ${source}`,
        );
      }
      parents.push(...parent.namedChildren);
    }
  }
});
