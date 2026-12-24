import assert from "node:assert/strict";
import { readFileSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { test } from "node:test";
import html from "@konomanoasa/tree-sitter-html";
import Parser from "tree-sitter";
import { createTreeSitter, root } from "../scripts/tree-sitter.js";
import { createParser } from "./support/parser.js";

function captureNodes(source) {
  const root = createParser().parse(source).rootNode;
  assert.ok(!root.hasError);
  const matches = new Parser.Query(html, html.HIGHLIGHTS_QUERY).captures(root);
  let end = 0;
  for (const { node } of matches) {
    assert.equal(node.childCount, 0, `${node.type} must be a leaf`);
    assert.ok(
      node.startIndex >= end,
      `overlapping capture at ${node.startIndex}`,
    );
    assert.ok(node.endIndex > node.startIndex);
    end = node.endIndex;
  }
  return matches;
}

function captures(source) {
  return captureNodes(source).map(({ name, node }) => [name, node.text]);
}

test("a mixed-case tag name, duplicate attributes and references retain their highlight captures", () => {
  assert.deepEqual(captures('<!doctype html><IMAGE id="x" ID=&amp;></image>'), [
    ["punctuation.delimiter", "<"],
    ["punctuation.delimiter", "!"],
    ["keyword", "doctype"],
    ["constant", "html"],
    ["punctuation.delimiter", ">"],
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
    ["tag.delimiter", "<"],
    ["tag.delimiter", "/"],
    ["tag", "image"],
    ["tag.delimiter", ">"],
  ]);
});

test("the first tag after the body retains its opening delimiter", () => {
  assert.deepEqual(captures("</body><br>").slice(-3), [
    ["tag.delimiter", "<"],
    ["tag", "br"],
    ["tag.delimiter", ">"],
  ]);
});

test("a slash in a tag keeps its capture across self-closing and recovered tags", () => {
  for (const { source, expected } of [
    { source: "<br/><svg/>", expected: ["<", "/", ">", "<", "/", ">"] },
    {
      source: "<p/ a/></p/>",
      expected: ["<", "/", "/", ">", "<", "/", "/", ">"],
    },
    { source: "<div/", expected: ["<", "/"] },
    { source: "<img src=x/>", expected: ["<", ">"] },
  ]) {
    assert.deepEqual(
      captures(source)
        .filter(([name]) => name === "tag.delimiter")
        .map(([, text]) => text),
      expected,
      source,
    );
  }
});

test("each numeric reference prefix has one capture and digits keep their spelling", () => {
  assert.deepEqual(
    captures("&#65;&#xAb;&#X0;&#x"),
    ["&#", "65", ";", "&#x", "Ab", ";", "&#X", "0", ";", "&#x"].map((text) => [
      "character.special",
      text,
    ]),
  );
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

test("processing instructions highlight target leaves and skip input errors", () => {
  assert.deepEqual(
    captures("<?build data?><?\0><?name\u0001>").filter(
      ([capture]) => capture === "keyword",
    ),
    [
      ["keyword", "build"],
      ["keyword", "name"],
    ],
  );
});

test("declaration and processing instruction keywords have their own ranges", () => {
  const source = "<!DocType html><?x?><svg><![CDATA[<b>]]></svg>";
  assert.deepEqual(
    captureNodes(source)
      .filter(
        ({ name }) => name === "keyword" || name === "punctuation.delimiter",
      )
      .map(({ name, node }) => [
        name,
        node.text,
        node.startIndex,
        node.endIndex,
      ]),
    [
      ["punctuation.delimiter", "<", 0, 1],
      ["punctuation.delimiter", "!", 1, 2],
      ["keyword", "DocType", 2, 9],
      ["punctuation.delimiter", ">", 14, 15],
      ["punctuation.delimiter", "<", 15, 16],
      ["punctuation.delimiter", "?", 16, 17],
      ["keyword", "x", 17, 18],
      ["punctuation.delimiter", "?", 18, 19],
      ["punctuation.delimiter", ">", 19, 20],
      ["punctuation.delimiter", "<", 25, 26],
      ["punctuation.delimiter", "!", 26, 27],
      ["punctuation.delimiter", "[", 27, 28],
      ["keyword", "CDATA", 28, 33],
      ["punctuation.delimiter", "[", 33, 34],
      ["punctuation.delimiter", "]", 37, 38],
      ["punctuation.delimiter", "]", 38, 39],
      ["punctuation.delimiter", ">", 39, 40],
    ],
  );
});

test("comment delimiters and recovered markers are captured once per delimiter", () => {
  for (const { source, expected } of [
    { source: "<!--a-->", expected: ["<!--", "a", "-->"] },
    { source: "<!--x<!--!>", expected: ["<!--", "x", "<", "!", "--!>"] },
    { source: "<!--->", expected: ["<!--", "->"] },
    { source: "</!b><?>", expected: ["<", "/", "!b", ">", "<", "?", ">"] },
    { source: "<!doc>", expected: ["<", "!", "doc", ">"] },
    {
      source: "</\uD800b><!\uD800>",
      expected: ["<", "/", "b", ">", "<", "!", ">"],
    },
    { source: "<![CDATA[a]]>", expected: ["<", "!", "[CDATA[a]]", ">"] },
  ]) {
    assert.deepEqual(
      captures(source),
      expected.map((text) => ["comment", text]),
      source,
    );
  }
});

test("the CLI separates the DOCTYPE keyword and tag delimiters while leaving body text uncolored", () => {
  using runner = createTreeSitter();
  const captures = join(runner.directory, "captures.txt");
  const config = join(runner.directory, "highlight.json");
  const { valid_captures } = JSON.parse(
    readFileSync(join(root, ".tsqueryrc.json"), "utf8"),
  );
  const names = Object.keys(valid_captures.highlights);
  writeFileSync(captures, `${names.join("\n")}\n`);
  const firstThemeColor = 17;
  writeFileSync(
    config,
    JSON.stringify({
      "parser-directories": [runner.directory],
      theme: Object.fromEntries(
        names.map((name, index) => [name, index + firstThemeColor]),
      ),
    }),
  );
  const result = runner.run(
    [
      "highlight",
      "--check",
      "--grammar-path",
      ".",
      "--captures-path",
      captures,
      "--config-path",
      config,
      "--html",
      "--layout",
      "fragment",
      "--style",
      "classes",
    ],
    {
      input: "<!DOCTYPE html><p>x</p>\n",
    },
  );
  assert.ifError(result.error);
  assert.equal(result.status, 0, result.stderr);
  const code = result.stdout.match(/<pre><code>(.*?)<[/]code><[/]pre>/s);
  assert.ok(code, result.stdout);
  const spans = code[1].matchAll(
    /<span class='([^']+)'>([^<]+)<[/]span>|([^<]+)/g,
  );
  assert.deepEqual(
    Array.from(spans, ([, classes = "", text, plain]) => [
      classes.replaceAll(" ", "."),
      (text ?? plain)
        .replaceAll("&lt;", "<")
        .replaceAll("&gt;", ">")
        .replaceAll("&amp;", "&"),
    ]),
    [
      ["punctuation.delimiter", "<"],
      ["punctuation.delimiter", "!"],
      ["keyword", "DOCTYPE"],
      ["", " "],
      ["constant", "html"],
      ["punctuation.delimiter", ">"],
      ["tag.delimiter", "<"],
      ["tag", "p"],
      ["tag.delimiter", ">"],
      ["", "x"],
      ["tag.delimiter", "<"],
      ["tag.delimiter", "/"],
      ["tag", "p"],
      ["tag.delimiter", ">"],
    ],
  );
});
