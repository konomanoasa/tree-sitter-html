import assert from "node:assert/strict";
import { test } from "node:test";
import language from "@konomanoasa/tree-sitter-html";
import Parser from "tree-sitter";

test("Node.js captures written tag names and exposes node metadata", () => {
  const parser = new Parser();
  parser.setLanguage(language);
  assert.equal(parser.getLanguage(), language);
  const source = "<!doctype html><p>text</p>";
  const root = parser.parse(source).rootNode;
  assert.equal(root.type, "document");
  assert.equal(root.hasError, false);
  assert.equal(root.text, source);
  assert.equal(root.descendantsOfType("syntax_issue").length, 0);
  assert.ok(
    language.nodeTypeInfo.some(
      (node) => node.type === "document" && node.named,
    ),
  );
  const tags = new Parser.Query(language, language.HIGHLIGHTS_QUERY)
    .captures(root)
    .filter((capture) => capture.name === "tag");
  assert.deepEqual(
    tags.map((capture) => capture.node.text),
    ["p", "p"],
  );
});

test("explicit elements require a start tag and only the five omissible starts have implied nodes", () => {
  const types = new Map(
    language.nodeTypeInfo
      .filter((node) => "fields" in node)
      .map((node) => [node.type, node.fields]),
  );
  const implied = [...types.keys()]
    .filter((type) => type.startsWith("implied_"))
    .sort();
  assert.deepEqual(implied, [
    "implied_body",
    "implied_colgroup",
    "implied_head",
    "implied_html",
    "implied_tbody",
  ]);
  for (const type of implied)
    assert.equal(types.get(type)?.start_tag, undefined, type);
  assert.equal(types.get("element")?.start_tag?.required, true);
  for (const field of ["head", "body"]) {
    const section = types.get("implied_html")?.[field];
    assert.equal(section?.required, true, field);
    assert.equal(section?.multiple, false, field);
  }
});
