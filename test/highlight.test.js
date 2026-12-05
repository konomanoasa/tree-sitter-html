import assert from "node:assert/strict";
import { test } from "node:test";
import html from "@konomanoasa/tree-sitter-html";
import Parser from "tree-sitter";
import { createParser } from "./support/parser.js";

function captures(source) {
  const root = createParser().parse(source).rootNode;
  assert.ok(!root.hasError);
  return new Parser.Query(html, html.HIGHLIGHTS_QUERY)
    .captures(root)
    .map(({ name, node }) => {
      assert.equal(node.childCount, 0, `${node.type} must be a leaf`);
      assert.ok(node.endIndex > node.startIndex);
      return [name, node.text];
    });
}

test("a legacy image name, duplicate attributes and references retain their highlight captures", () => {
  assert.deepEqual(captures('<!doctype html><IMAGE id="x" ID=&amp;>'), [
    ["keyword", "<!doctype"],
    ["constant", "html"],
    ["tag.delimiter", "<"],
    ["tag", "IMAGE"],
    ["tag.attribute", "id"],
    ["operator", "="],
    ["punctuation.delimiter", '"'],
    ["string", "x"],
    ["punctuation.delimiter", '"'],
    ["tag.attribute", "ID"],
    ["operator", "="],
    ["character.special", "&"],
    ["character.special", "amp"],
    ["character.special", ";"],
    ["tag.delimiter", ">"],
  ]);
});

test("malformed composite names highlight their written parts around input errors", () => {
  assert.deepEqual(
    captures("<x-\0y a\0b></x-\0y>").filter(
      ([capture]) => capture === "tag" || capture === "tag.attribute",
    ),
    [
      ["tag", "x-"],
      ["tag", "y"],
      ["tag.attribute", "a"],
      ["tag.attribute", "b"],
      ["tag", "x-"],
      ["tag", "y"],
    ],
  );
});

test("comment and foreign CDATA delimiters use their owning context", () => {
  assert.deepEqual(
    captures("<!--a--></!b><?><svg><![CDATA[<b>]]></svg>").filter(
      ([capture]) =>
        capture === "comment" || capture === "punctuation.delimiter",
    ),
    [
      ["comment", "<!--"],
      ["comment", "a"],
      ["comment", "-->"],
      ["comment", "</"],
      ["comment", "!b"],
      ["comment", ">"],
      ["comment", "<?"],
      ["comment", ">"],
      ["punctuation.delimiter", "<![CDATA["],
      ["punctuation.delimiter", "]]>"],
    ],
  );
});
