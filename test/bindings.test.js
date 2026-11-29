import assert from "node:assert/strict";
import { test } from "node:test";
import html from "@konomanoasa/tree-sitter-html";
import Parser from "tree-sitter";

test("the packaged HTML language captures written tag names and exposes node metadata", () => {
  const parser = new Parser();
  parser.setLanguage(html);
  const tree = parser.parse("<!doctype html><p>text</p>");
  assert.ok(!tree.rootNode.hasError);
  assert.equal(tree.rootNode.descendantsOfType("syntax_issue").length, 0);
  assert.ok(
    html.nodeTypeInfo.some((node) => node.type === "document" && node.named),
  );
  const tags = new Parser.Query(html, html.HIGHLIGHTS_QUERY)
    .captures(tree.rootNode)
    .filter((capture) => capture.name === "tag");
  assert.deepEqual(
    tags.map((capture) => capture.node.text),
    ["p", "p"],
  );
});
