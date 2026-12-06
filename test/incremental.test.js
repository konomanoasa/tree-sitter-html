import assert from "node:assert/strict";
import { test } from "node:test";
import { createParser } from "./support/parser.js";

function snapshot(node) {
  return [
    node.type,
    node.startIndex,
    node.endIndex,
    node.startPosition,
    node.endPosition,
    ...node.children.map((child, index) => [
      node.fieldNameForChild(index),
      snapshot(child),
    ]),
  ];
}

const prefix = "<!doctype html><html><head><title>T</title></head><body>";
const suffix = "</body></html>";

test("editing a processing target changes the issue, its owner and the recovered text", () => {
  const parser = createParser();
  const first = "invalid_first_character_of_processing_instruction_target";
  const later = "invalid_processing_instruction_target";
  const eof = "eof_in_processing_instruction";
  let source = "<?";
  let tree = parser.parse(source);
  for (const { at, remove = 0, insert, reason, text = "", rest = "" } of [
    { at: 2, insert: ">", reason: first, text: ">" },
    { at: 2, insert: "?", reason: first, text: "?" },
    { at: 2, remove: 1, insert: "1x", reason: first, text: "1", rest: "x" },
    { at: 2, remove: 1, insert: "_", reason: null },
    { at: 3, insert: "!", reason: later, text: "!", rest: "x" },
    { at: 2, remove: 2, insert: "é", reason: first, text: "é", rest: "x" },
    { at: 2, remove: 3, insert: "", reason: eof },
  ]) {
    tree.edit({
      startIndex: at,
      oldEndIndex: at + remove,
      newEndIndex: at + insert.length,
      startPosition: { row: 0, column: at },
      oldEndPosition: { row: 0, column: at + remove },
      newEndPosition: { row: 0, column: at + insert.length },
    });
    source = source.slice(0, at) + insert + source.slice(at + remove);
    tree = parser.parse(source, tree);
    assert.deepEqual(
      snapshot(tree.rootNode),
      snapshot(createParser().parse(source).rootNode),
      source,
    );
    const owner = tree.rootNode.firstNamedChild;
    assert.ok(owner);
    assert.equal(
      owner.type,
      reason && reason !== eof ? "bogus_comment" : "processing_instruction",
    );
    assert.equal(owner.text, source);
    assert.deepEqual(
      owner
        .childrenForFieldName("issue")
        .map((n) => [n.firstNamedChild?.firstNamedChild?.type, n.text]),
      reason ? [[reason, text]] : [],
    );
    assert.equal(
      owner
        .descendantsOfType("comment_text")
        .map((n) => n.text)
        .join(""),
      rest,
    );
    if (reason === later)
      assert.equal(owner.childForFieldName("target")?.text, "_");
  }
});

test("editing the script escape and end tag updates their EOF issues independently", () => {
  const parser = createParser();
  const escaped = "eof_in_script_html_comment_like_text";
  const missing = "missing_end_tag";
  let source = "<!doctype html><script>";
  let tree = parser.parse(source);
  for (const { remove = 0, append = "", expected } of [
    { append: "<!-", expected: [missing] },
    { append: "-x", expected: [escaped, missing] },
    { append: "-->", expected: [missing] },
    { append: "</script>", expected: [] },
    { remove: "</script>".length, expected: [missing] },
    { remove: "-->".length, expected: [escaped, missing] },
    {
      append: "<ScRiPt>\0",
      expected: ["unexpected_null_character", escaped, missing],
    },
    {
      append: "</script>",
      expected: ["unexpected_null_character", escaped, missing],
    },
    { append: "</script>", expected: ["unexpected_null_character"] },
  ]) {
    const start = source.length - remove;
    const next = source.slice(0, start) + append;
    tree.edit({
      startIndex: start,
      oldEndIndex: source.length,
      newEndIndex: next.length,
      startPosition: { row: 0, column: start },
      oldEndPosition: { row: 0, column: source.length },
      newEndPosition: { row: 0, column: next.length },
    });
    source = next;
    tree = parser.parse(source, tree);
    const root = tree.rootNode;
    assert.ok(!root.hasError, source);
    assert.deepEqual(
      snapshot(root),
      snapshot(createParser().parse(source).rootNode),
      source,
    );
    const script = root.descendantsOfType("element")[0];
    const issues = script.childrenForFieldName("issue");
    assert.deepEqual(
      issues.map((n) => n.firstNamedChild?.firstNamedChild?.type),
      expected,
      source,
    );
    for (const issue of issues.filter(
      (n) => n.firstNamedChild?.type === "incomplete_syntax",
    )) {
      assert.deepEqual(
        [issue.startIndex, issue.endIndex],
        [source.length, source.length],
        source,
      );
    }
  }
});

test("editing the initial DOCTYPE changes the owners of the table, following text and paragraph end", () => {
  const parser = createParser();
  let source = "<p>x<table></table>y</p>";
  let tree = parser.parse(source);
  for (const { before, after, quirks } of [
    { before: "", after: "<!doctype html>", quirks: false },
    { before: "html", after: "other", quirks: true },
    {
      before: "other",
      after: 'html PUBLIC "-//W3C//DTD HTML 4.01 Transitional//EN"',
      quirks: true,
    },
    { before: 'EN"', after: 'EN" "s"', quirks: false },
    { before: '"s"', after: '""', quirks: true },
    {
      before:
        '<!doctype html PUBLIC "-//W3C//DTD HTML 4.01 Transitional//EN" "">',
      after: "<!doctype html>",
      quirks: false,
    },
    { before: "<!doctype html>", after: "", quirks: true },
  ]) {
    const start = source.indexOf(before);
    assert.ok(start >= 0);
    const oldEnd = start + before.length;
    const newEnd = start + after.length;
    tree.edit({
      startIndex: start,
      oldEndIndex: oldEnd,
      newEndIndex: newEnd,
      startPosition: { row: 0, column: start },
      oldEndPosition: { row: 0, column: oldEnd },
      newEndPosition: { row: 0, column: newEnd },
    });
    source = source.slice(0, start) + after + source.slice(oldEnd);
    tree = parser.parse(source, tree);
    const root = tree.rootNode;
    assert.ok(!root.hasError, source);
    assert.deepEqual(
      snapshot(root),
      snapshot(createParser().parse(source).rootNode),
      source,
    );
    const [paragraph, table] = root.descendantsOfType("element");
    const owner = quirks ? paragraph : paragraph.parent;
    assert.equal(table.parent?.id, owner?.id, source);
    assert.equal(table.nextNamedSibling?.text, "y", source);
    assert.equal(
      paragraph.childForFieldName("end_tag")?.text,
      quirks ? "</p>" : undefined,
      source,
    );
    assert.deepEqual(
      root.descendantsOfType("unexpected_end_tag").map((n) => n.text),
      quirks ? [] : ["</p>"],
      source,
    );
  }
});

test("editing a DOCTYPE identifier updates its value and closing quote issues independently", () => {
  for (const [declaration, kind, prefixOutcome] of [
    ['SYSTEM "', "system", "incomplete_syntax"],
    ["PUBLIC '", "public", "invalid_syntax"],
    ["PUBLIC 'id' '", "system", "incomplete_syntax"],
  ]) {
    const parser = createParser();
    const prefix = `<!doctype html ${declaration}about:leg`;
    const quote = declaration.at(-1);
    const exactOutcome = kind === "public" ? "invalid_syntax" : undefined;
    let source = prefix;
    let tree = parser.parse(source);
    for (const [tail, valueOutcome, quoteOutcome] of [
      ["", prefixOutcome, "incomplete_syntax"],
      ["x", "invalid_syntax", "incomplete_syntax"],
      [">", "invalid_syntax", "invalid_syntax"],
      [quote, "invalid_syntax", undefined],
      ["acy-compat", exactOutcome, "incomplete_syntax"],
      ["acy-compat>", exactOutcome, "invalid_syntax"],
      [`acy-compat${quote}>`, exactOutcome, undefined],
      ["", prefixOutcome, "incomplete_syntax"],
    ]) {
      const next = prefix + tail;
      if (source !== next) {
        tree.edit({
          startIndex: prefix.length,
          oldEndIndex: source.length,
          newEndIndex: next.length,
          startPosition: { row: 0, column: prefix.length },
          oldEndPosition: { row: 0, column: source.length },
          newEndPosition: { row: 0, column: next.length },
        });
        tree = parser.parse(next, tree);
        source = next;
      }
      const root = tree.rootNode;
      assert.ok(!root.hasError, source);
      assert.deepEqual(
        snapshot(root),
        snapshot(createParser().parse(source).rootNode),
        source,
      );
      const reason = root.descendantsOfType(
        `nonconforming_doctype_${kind}_identifier`,
      )[0];
      assert.equal(reason?.parent?.type, valueOutcome, source);
      const identifier = (reason ?? root.firstNamedChild).childForFieldName(
        `${kind}_identifier`,
      );
      assert.ok(identifier, source);
      assert.equal(
        identifier.text,
        `${quote}about:leg${tail}`.split(">")[0],
        source,
      );
      const missing = identifier.descendantsOfType(
        "missing_doctype_identifier_quote",
      )[0];
      assert.equal(missing?.parent?.type, quoteOutcome, source);
      if (missing) {
        assert.equal(missing.startIndex, identifier.endIndex, source);
        assert.equal(missing.endIndex, identifier.endIndex, source);
      }
    }
  }
});

test("terminal tag names retain repairable issues until their name is delimited", () => {
  const longName = `x-${"a".repeat(128)}猫`;
  for (const [before, tag, reason, repair] of [
    ["<div><b>x", "</di", "unexpected_end_tag", "v>"],
    ["<h1><b>x", "</H", "unexpected_end_tag", "5>"],
    ["<h1>x</", "H2", "mismatched_end_tag_name", "-other></h1>"],
    ["<ruby><span><", "RT", "misplaced_ruby_start_tag", "-other>"],
    ["<", "RTC", "misplaced_ruby_start_tag", "-other>"],
    ["<select><option><div><", "HR", "misplaced_select_start_tag", "-other>"],
    ["<div><b>x", "</div", "missing_end_tag", "-other></b></div>"],
    ["<p><b>x", "<p", "missing_end_tag", "icture></picture></b></p>"],
    ["<body>", "<tr", "unexpected_start_tag", "ack>"],
    ["<frameset>", "<f", "unexpected_start_tag", "rame>"],
    ["<frameset>", "<x", "unexpected_start_tag", ""],
    ["<template><col>", "<tem", "unexpected_start_tag", "plate>"],
    ["<template><col>", "<tr", "unexpected_start_tag", ""],
    ["<head><noscript>", "<li", "missing_end_tag", "nk></noscript>"],
    ["<head><noscript>", "<div", "missing_end_tag", ""],
    ["<div><template><b>", "</di", "unexpected_end_tag", ""],
    ["<dialog></dialog><b>", "</dia", "unexpected_end_tag", ""],
    ["<table><colgroup>", "</colg", "unexpected_end_tag", "roup>"],
    ["<table>", "<sc", "misplaced_table_element", "ript>"],
    [
      "<template><caption></caption>",
      "<sc",
      "misplaced_table_element",
      "ript>",
    ],
    ["<table>", "<span", "misplaced_table_element", ""],
    ["<table><select><option>", "<input", "misplaced_table_element", "-field>"],
    ["<table><svg><g>", "<div", "misplaced_table_element", "ision>"],
    ["<table><colgroup>", "<div", "misplaced_table_element", ""],
    ["<table>", "<th", "missing_row_start_tag", "ead>"],
    ["<head></head>", "<meta", "misplaced_head_content", "data>"],
    ["<body></body>", "</h", "content_after_body", "tml>"],
    ["<html><body></body></html>", "</h", "content_after_body", ""],
    ["<frameset></frameset>x<div>", "<nof", "content_after_body", "rames>"],
    ["<frameset></frameset></html>x", "<h", "content_after_body", "tml>"],
    ["<frameset></frameset>x", "</h", "content_after_body", "tml>"],
    ["<frameset></frameset></html>x", "</h", "content_after_body", ""],
    [
      `<${longName}-end><b>`,
      `</${longName.toUpperCase()}`,
      "unexpected_end_tag",
      "-end>",
    ],
    [`<${longName}-end><section>`, `</${longName}`, "unexpected_end_tag", ""],
    ["<svg><giraffe>", "</g", "unexpected_end_tag", "iraffe>"],
    ["<x-�-name>", "</x-\0", "unexpected_end_tag", "-name>"],
  ]) {
    const parser = createParser();
    const start = before.length;
    const end = start + tag.length;
    let source = before + tag;
    let tree = parser.parse(source);
    const atEof = repair ? "incomplete_syntax" : "invalid_syntax";
    for (const [tail, expected] of [
      ["", atEof],
      [" ", "invalid_syntax"],
      ["", atEof],
      ["/>", "invalid_syntax"],
      ["", atEof],
      [repair || ">", repair ? "" : "invalid_syntax"],
      ["", atEof],
    ]) {
      const next = before + tag + tail;
      if (next !== source) {
        tree.edit({
          startIndex: end,
          oldEndIndex: source.length,
          newEndIndex: next.length,
          startPosition: { row: 0, column: end },
          oldEndPosition: { row: 0, column: source.length },
          newEndPosition: { row: 0, column: next.length },
        });
        tree = parser.parse(next, tree);
        source = next;
      }
      const root = tree.rootNode;
      assert.ok(!root.hasError, source);
      assert.deepEqual(
        snapshot(root),
        snapshot(createParser().parse(source).rootNode),
        source,
      );
      const reasons = root
        .descendantsOfType(reason)
        .filter((node) => node.startIndex === start);
      assert.deepEqual(
        reasons.map((node) => node.parent?.type),
        expected ? [expected] : [],
        source,
      );
      for (const node of reasons) {
        const issue = node.parent?.parent;
        assert.equal(issue?.type, "syntax_issue", source);
        assert.equal(issue.startIndex, start, source);
        let issueEnd = source.length;
        if (reason === "missing_end_tag" || reason === "missing_row_start_tag")
          issueEnd = start;
        if (before.endsWith("<") || before.endsWith("</")) issueEnd = end;
        assert.equal(issue.endIndex, issueEnd, source);
      }
    }
  }
});

test("whitespace-only modes update their issues as an EOF reference becomes whitespace", () => {
  for (const [prefix, reason] of [
    ["<template><col>&", "misplaced_table_text"],
    ["<template><caption></caption> &Tab;\0&", "misplaced_table_text"],
    ["<table><tr>&", "misplaced_table_text"],
    ["<table><colgroup>&", "misplaced_table_text"],
    ["<frameset>&", "misplaced_frameset_text"],
    ["<body></body>&", "content_after_body"],
    ["<div></body>&", "content_after_body"],
    ["<head><noscript>&", "missing_end_tag"],
  ]) {
    const parser = createParser();
    const start = prefix.length - 1;
    let source = prefix;
    let tree = parser.parse(source);
    for (const [tail, expected] of [
      ["", "incomplete_syntax"],
      ["Ta", "incomplete_syntax"],
      ["Tab;", ""],
      ["#x2", "incomplete_syntax"],
      ["#x20;", ""],
      ["#6", "invalid_syntax"],
      ["#32;", ""],
      ["#3", "incomplete_syntax"],
      ["", "incomplete_syntax"],
    ]) {
      const next = prefix + tail;
      tree.edit({
        startIndex: prefix.length,
        oldEndIndex: source.length,
        newEndIndex: next.length,
        startPosition: { row: 0, column: prefix.length },
        oldEndPosition: { row: 0, column: source.length },
        newEndPosition: { row: 0, column: next.length },
      });
      source = next;
      tree = parser.parse(source, tree);
      const root = tree.rootNode;
      assert.ok(!root.hasError, source);
      assert.deepEqual(
        snapshot(root),
        snapshot(createParser().parse(source).rootNode),
        source,
      );
      const text = reason === "missing_end_tag" ? "" : `&${tail}`;
      assert.deepEqual(
        root
          .descendantsOfType(reason)
          .filter((n) => n.startIndex === start)
          .map((n) => [n.parent?.type, n.text]),
        expected ? [[expected, text]] : [],
        source,
      );
    }
  }
});

test("appending or removing a character reclassifies earlier template whitespace and references", () => {
  const parser = createParser();
  const before = "<template><tr></tr> &Tab;\0&#32;";
  let source = before;
  let tree = parser.parse(source);
  for (const { tail, outcome, parts } of [
    {
      tail: "x",
      outcome: "invalid_syntax",
      parts: [" ", "&Tab;", "&#32;", "x"],
    },
    {
      tail: "&Ta",
      outcome: "incomplete_syntax",
      parts: [" ", "&Tab;", "&#32;", "&Ta"],
    },
    { tail: "&Tab;", outcome: "", parts: [] },
    { tail: "<!--c-->x", outcome: "invalid_syntax", parts: ["x"] },
    { tail: "", outcome: "", parts: [] },
  ]) {
    const next = before + tail;
    tree.edit({
      startIndex: before.length,
      oldEndIndex: source.length,
      newEndIndex: next.length,
      startPosition: { row: 0, column: before.length },
      oldEndPosition: { row: 0, column: source.length },
      newEndPosition: { row: 0, column: next.length },
    });
    source = next;
    tree = parser.parse(source, tree);
    assert.deepEqual(
      snapshot(tree.rootNode),
      snapshot(createParser().parse(source).rootNode),
      source,
    );
    assert.ok(!tree.rootNode.hasError, source);
    assert.deepEqual(
      tree.rootNode
        .descendantsOfType("misplaced_table_text")
        .map((n) => [n.text, n.parent?.type]),
      parts.map((part) => [part, outcome]),
      source,
    );
  }
});

test("renaming an arbitrary ancestor updates the outcome on the final closing name", () => {
  const parser = createParser();
  const source = "<x-first><b></x-f";
  const index = source.indexOf("first");
  let tree = parser.parse(source);
  for (const letter of ["t", "f"]) {
    tree.edit({
      startIndex: index,
      oldEndIndex: index + 1,
      newEndIndex: index + 1,
      startPosition: { row: 0, column: index },
      oldEndPosition: { row: 0, column: index + 1 },
      newEndPosition: { row: 0, column: index + 1 },
    });
    const input = source.slice(0, index) + letter + source.slice(index + 1);
    tree = parser.parse(input, tree);
    assert.deepEqual(
      snapshot(tree.rootNode),
      snapshot(createParser().parse(input).rootNode),
    );
    assert.deepEqual(
      tree.rootNode
        .descendantsOfType("unexpected_end_tag")
        .map((node) => node.parent?.type),
      [letter === "f" ? "incomplete_syntax" : "invalid_syntax"],
    );
  }
});

for (const { name, initial, edits } of [
  {
    name: "inserting an earlier object end exposes outer formatting to three later namesakes",
    initial: "<b><object><b><b><b></b></b></b></object><div></b>",
    edits: [
      { offset: 11, removed: 0, inserted: "</object>" },
      { offset: 11, removed: 9, inserted: "" },
    ],
  },
  {
    name: "changing an earlier attribute updates eviction across a later block",
    initial: "<b><b><b><b></b></b></b><div></b>x</div>",
    edits: [
      { offset: 2, removed: 0, inserted: " x" },
      { offset: 2, removed: 2, inserted: "" },
    ],
  },
  {
    name: "changing the first crossed name updates the remaining block and formatting ends",
    initial: "<b><i><li></i></b>x</li>y",
    edits: [
      { offset: 12, removed: 1, inserted: "b" },
      { offset: 12, removed: 1, inserted: "i" },
    ],
  },
  {
    name: "closing and reopening an object marker changes the formatting left after a cell",
    initial: "<table><td><b><object></td>t</b>",
    edits: [
      { offset: 22, removed: 0, inserted: "</object>" },
      { offset: 22, removed: 9, inserted: "" },
    ],
  },
  {
    name: "reconstructing a formatting copy changes the namespace after a select end",
    initial: "<math><mi><select><b></select><mglyph/>",
    edits: [
      { offset: 30, removed: 0, inserted: "x" },
      { offset: 30, removed: 1, inserted: "" },
    ],
  },
  {
    name: "renaming rtc outside ruby updates the diagnostic on rt after a nested element closes",
    initial: "<rtc><span></span><rt>x</rt></rtc>",
    edits: [
      { offset: 3, removed: 1, inserted: "x" },
      { offset: 3, removed: 1, inserted: "c" },
    ],
  },
  {
    name: "removing and restoring an intervening span changes the ruby start name diagnostic",
    initial: "<ruby><span><rt>A</rt></span></ruby>",
    edits: [
      { offset: 6, removed: 6, inserted: "" },
      { offset: 6, removed: 0, inserted: "<span>" },
    ],
  },
  {
    name: "removing and restoring the open option changes a later hr start name diagnostic",
    initial: "<select><option><div><hr></div></option></select>",
    edits: [
      { offset: 8, removed: 8, inserted: "" },
      { offset: 8, removed: 0, inserted: "<option>" },
    ],
  },
  {
    name: "inserting and removing a template changes the scope of a ruby annotation start",
    initial: "<ruby><rt>A<rp>B</rp></rt></ruby>",
    edits: [
      { offset: 6, removed: 0, inserted: "<template>" },
      { offset: 6, removed: 10, inserted: "" },
    ],
  },
  {
    name: "inserting and removing select changes the owner of an optgroup after an option",
    initial: "<optgroup><option>A<optgroup>B</optgroup></optgroup>",
    edits: [
      { offset: 0, removed: 0, inserted: "<select>" },
      { offset: 0, removed: 8, inserted: "" },
    ],
  },
  {
    name: "renaming the inner heading changes whether its closing name has an issue",
    initial: "<h1><div><h2>x</h1>y</div></h3>",
    edits: [
      { offset: 11, removed: 1, inserted: "1" },
      { offset: 11, removed: 1, inserted: "2" },
    ],
  },
  {
    name: "changing a template's first child selects and restores the following row's owner",
    initial:
      "<template><span></span><template><col></template>x&#32;<div>y</div><tr></tr></template>",
    edits: [
      { offset: 10, removed: 13, inserted: "<tbody></tbody>" },
      { offset: 10, removed: 15, inserted: "<span></span>" },
    ],
  },
  {
    name: "adding and removing the first list item's closing tag",
    initial: "<ul><li>A<li>B</ul>",
    edits: [
      { offset: 9, removed: 0, inserted: "</li>" },
      { offset: 9, removed: 5, inserted: "" },
    ],
  },
  {
    name: "removing and restoring a duplicate attribute",
    initial: "<div id=a id=b></div>",
    edits: [
      { offset: 10, removed: 2, inserted: "class" },
      { offset: 10, removed: 5, inserted: "ID" },
    ],
  },
  {
    name: "exposing a closing tag inside a comment and restoring its owner",
    initial: "<x-a><x-b><!--</x-a>--></x-b></x-a></x-a>",
    edits: [
      { offset: 10, removed: 4, inserted: "" },
      { offset: 10, removed: 0, inserted: "<!--" },
    ],
  },
  {
    name: "renaming both copies of a custom tag",
    initial: "<x-one>text</x-one>",
    edits: [
      { offset: 3, removed: 3, inserted: "two" },
      { offset: 15, removed: 3, inserted: "two" },
    ],
  },
  {
    name: "switching between RCDATA and RAWTEXT and repairing the end tag",
    initial: "<style>&amp;</style>",
    edits: [
      { offset: 1, removed: 5, inserted: "textarea" },
      { offset: 17, removed: 5, inserted: "textarea" },
      { offset: 1, removed: 8, inserted: "style" },
      { offset: 14, removed: 8, inserted: "style" },
    ],
  },
  {
    name: "repairing a quoted attribute and restoring its following element",
    initial: '<div title="x"><br></div>',
    edits: [
      { offset: 13, removed: 1, inserted: "" },
      { offset: 13, removed: 0, inserted: '"' },
    ],
  },
  {
    name: "editing a script escape changes which end tag terminates its text",
    initial: "<script><!--><script></script><p>X</p>",
    edits: [
      { offset: 12, removed: 0, inserted: "x" },
      { offset: 12, removed: 1, inserted: "-" },
      { offset: 12, removed: 1, inserted: "" },
    ],
  },
  {
    name: "renaming image to img and back updates the name diagnostic",
    initial: "<image src=x><p>y</p>",
    edits: [
      { offset: 1, removed: 5, inserted: "img" },
      { offset: 1, removed: 3, inserted: "image" },
    ],
  },
  {
    name: "changing a foreign integration encoding around its child",
    initial:
      '<math><annotation-xml encoding="text/html"><image/><br></annotation-xml></math>',
    edits: [
      { offset: 32, removed: 9, inserted: "text/xml" },
      { offset: 32, removed: 8, inserted: "text/html" },
    ],
  },
  {
    name: "changing an unrelated custom closing name into an ancestor and back",
    initial: "<x-a><x-b>X</x-q>Y</x-b></x-a>",
    edits: [
      { offset: 15, removed: 1, inserted: "a" },
      { offset: 15, removed: 1, inserted: "q" },
    ],
  },
  {
    name: "inserting and removing a template changes which div owns the first end tag",
    initial: "<div><span></div>x</span></template></div>",
    edits: [
      { offset: 5, removed: 0, inserted: "<template>" },
      { offset: 5, removed: 10, inserted: "" },
    ],
  },
  {
    name: "inserting and removing a table cell hides and restores the outer div",
    initial: "<div><span></div>x</span></td></tr></table></div>",
    edits: [
      { offset: 5, removed: 0, inserted: "<table><tr><td>" },
      { offset: 5, removed: 15, inserted: "" },
    ],
  },
  {
    name: "entering and leaving HTML integration switches the template end tag owner",
    initial: "<template><svg><template></template></svg></template>",
    edits: [
      { offset: 25, removed: 0, inserted: "<foreignObject><span>" },
      { offset: 25, removed: 21, inserted: "" },
    ],
  },
  {
    name: "inserting and removing a section changes a planned custom end tag",
    initial: "<x-a><x-b></x-a>x</x-b></section></x-a>",
    edits: [
      { offset: 5, removed: 0, inserted: "<section>" },
      { offset: 5, removed: 9, inserted: "" },
    ],
  },
  {
    name: "inserting and removing a table cell end before an omitted row and group end",
    initial: "<table><thead><tr><th>A<tbody><tr><td>B</table>",
    edits: [
      { offset: 23, removed: 0, inserted: "</th>" },
      { offset: 23, removed: 5, inserted: "" },
    ],
  },
  {
    name: "editing a whitespace reference closes and reopens its column group",
    initial: "<table><colgroup>&#32;<col></table>",
    edits: [
      { offset: 19, removed: 2, inserted: "65" },
      { offset: 19, removed: 2, inserted: "32" },
    ],
  },
  {
    name: "changing an ancestor end switches between form removal and document tail reprocessing",
    initial: "<form><x-a></form><!--c-->x</x-a></form>",
    edits: [
      { offset: 13, removed: 4, inserted: "body" },
      { offset: 13, removed: 4, inserted: "html" },
      { offset: 13, removed: 4, inserted: "form" },
    ],
  },
  {
    name: "inserting and deleting text reconstructs an implicitly popped namesake",
    initial: "<b><span><b>x</span></b>y",
    edits: [
      { offset: 20, removed: 0, inserted: "z" },
      { offset: 20, removed: 1, inserted: "" },
    ],
  },
  {
    name: "changing the name between reconstructed namesakes changes which end pops the younger entry",
    initial: "<p><b><i><b>x</p>y</i></b></b>",
    edits: [
      { offset: 20, removed: 1, inserted: "b" },
      { offset: 20, removed: 1, inserted: "i" },
    ],
  },
  {
    name: "moving reconstructed ends into and out of a following block refreshes their ownership",
    initial: "<p><b><i><b>x</p>y</i></b></b>",
    edits: [
      { offset: 17, removed: 0, inserted: "<div>" },
      { offset: 35, removed: 0, inserted: "</div>" },
      { offset: 35, removed: 6, inserted: "" },
      { offset: 17, removed: 5, inserted: "" },
    ],
  },
  {
    name: "editing an earlier paragraph changes which equivalent formatting entry survives",
    initial: "<p><b a=x></p><p><b a=x><b a=x><b a=x></p>x</b></b></b></b>",
    edits: [
      { offset: 8, removed: 1, inserted: "y" },
      { offset: 8, removed: 1, inserted: "x" },
      { offset: 58, removed: 1, inserted: "" },
      { offset: 58, removed: 0, inserted: ">" },
    ],
  },
  {
    name: "editing the fourth formatting token's attributes evicts and restores an earlier entry",
    initial: "<p><b a=x><b a=x><b a=x><b a=y></p>x</b></b></b></b>",
    edits: [
      { offset: 29, removed: 1, inserted: "x" },
      { offset: 29, removed: 1, inserted: "y" },
    ],
  },
  {
    name: "changing a block into a span changes ownership of a crossing formatting end",
    initial: "<b><div>x</b>y</div>z",
    edits: [
      { offset: 4, removed: 3, inserted: "span" },
      { offset: 17, removed: 3, inserted: "span" },
      { offset: 17, removed: 4, inserted: "div" },
      { offset: 4, removed: 4, inserted: "div" },
    ],
  },
  {
    name: "removing and restoring an inner form end changes foreign ancestor matching",
    initial:
      "<svg><g><foreignObject><form><svg></form><foreignObject><form><math></form></g>x",
    edits: [
      { offset: 68, removed: 7, inserted: "" },
      { offset: 68, removed: 0, inserted: "</form>" },
    ],
  },
  {
    name: "renaming a table form changes whether the next form is ignored",
    initial: "<table><form><form></form></table><form>F</form>",
    edits: [
      { offset: 8, removed: 4, inserted: "meta" },
      { offset: 8, removed: 4, inserted: "form" },
    ],
  },
  {
    name: "repairing adjacent duplicate attributes on an end tag and undoing the repair",
    initial: '<div>A</div/id="a"ID=b />B',
    edits: [
      { offset: 18, removed: 2, inserted: " class" },
      { offset: 18, removed: 6, inserted: "ID" },
    ],
  },
  {
    name: "renaming a paragraph parent into and out of a custom element name",
    initial: "<xy><p>A</xy>",
    edits: [
      { offset: 2, removed: 0, inserted: "-" },
      { offset: 12, removed: 0, inserted: "-" },
      { offset: 12, removed: 1, inserted: "" },
      { offset: 2, removed: 1, inserted: "" },
    ],
  },
]) {
  test(name, () => {
    const incremental = createParser();
    let source = prefix + initial + suffix;
    let tree = incremental.parse(source);
    assert.ok(!tree.rootNode.hasError);
    for (const { offset, removed, inserted } of edits) {
      const index = prefix.length + offset;
      const end = index + removed;
      const newEnd = index + inserted.length;
      tree.edit({
        startIndex: index,
        oldEndIndex: end,
        newEndIndex: newEnd,
        startPosition: { row: 0, column: index },
        oldEndPosition: { row: 0, column: end },
        newEndPosition: { row: 0, column: newEnd },
      });
      source = source.slice(0, index) + inserted + source.slice(end);
      tree = incremental.parse(source, tree);
      assert.deepEqual(
        snapshot(tree.rootNode),
        snapshot(createParser().parse(source).rootNode),
      );
    }
  });
}

test("a completed formatting group preserves the diagnoses of an edited later group", () => {
  const entries = 73;
  const completed = "<p><b></p><p><b></p>x</b></b>";
  const starts = completed + "<p><b></p>".repeat(entries);
  const at = starts.lastIndexOf("<b>") + 2;
  const parser = createParser();
  let tree;
  let previous = "";
  for (const attribute of ["", " id=x", ""]) {
    const prefix = `${starts.slice(0, at)}${attribute}${starts.slice(at)}x`;
    const source = prefix + "</b>".repeat(entries);
    if (tree) {
      tree.edit({
        startIndex: at,
        oldEndIndex: at + previous.length,
        newEndIndex: at + attribute.length,
        startPosition: { row: 0, column: at },
        oldEndPosition: { row: 0, column: at + previous.length },
        newEndPosition: { row: 0, column: at + attribute.length },
      });
    }
    tree = parser.parse(source, tree);
    assert.deepEqual(
      snapshot(tree.rootNode),
      snapshot(createParser().parse(source).rootNode),
    );
    const accepted = attribute ? 4 : 3;
    assert.deepEqual(
      tree.rootNode
        .descendantsOfType("unexpected_end_tag")
        .map((node) => node.startIndex),
      Array.from(
        { length: entries - accepted },
        (_, i) => prefix.length + 4 * (accepted + i),
      ),
    );
    previous = attribute;
  }
});

test("changing a hidden input to text and back switches the body field and frameset diagnostics", () => {
  const parser = createParser();
  const prefix = "<!doctype html><html><input type=";
  const frameset = "<frameset></frameset>";
  const start = prefix.length;
  let oldEnd = start;
  let tree;
  for (const value of ["hidden", "text", "hidden"]) {
    const end = start + value.length;
    const source = `${prefix}${value}>${frameset}x<div>y</div></html>`;
    tree?.edit({
      startIndex: start,
      oldEndIndex: oldEnd,
      newEndIndex: end,
      startPosition: { row: 0, column: start },
      oldEndPosition: { row: 0, column: oldEnd },
      newEndPosition: { row: 0, column: end },
    });
    tree = parser.parse(source, tree);
    oldEnd = end;
    assert.ok(!tree.rootNode.hasError);
    assert.deepEqual(
      snapshot(tree.rootNode),
      snapshot(createParser().parse(source).rootNode),
    );
    const html = tree.rootNode.childForFieldName("document_element");
    const body = html?.childForFieldName("body");
    assert.ok(body);
    assert.deepEqual(
      tree.rootNode.descendantsOfType("content_after_body").map((n) => n.text),
      value === "hidden" ? ["x", "<div>", "y", "</div>"] : [],
    );
    if (value === "hidden") {
      assert.equal(body.text, frameset);
      assert.equal(body.startIndex, end + 1);
      assert.equal(body.previousNamedSibling?.type, "implied_body");
      assert.equal(body.previousNamedSibling?.text, "<input type=hidden>");
      assert.equal(body.previousNamedSibling?.endIndex, body.startIndex);
    } else {
      assert.equal(body.type, "implied_body");
      assert.deepEqual(
        body
          .descendantsOfType(["unexpected_start_tag", "unexpected_end_tag"])
          .map((n) => n.text),
        ["<frameset>", "</frameset>"],
      );
    }
  }
});

test("editing the inner anchor name updates the outer anchor boundary after select", () => {
  const parser = createParser();
  const before = "<a><select><";
  let source = `${before}a`;
  let tree = parser.parse(source);
  const outerIssue = tree.rootNode
    .descendantsOfType("element")[0]
    .childForFieldName("issue");
  assert.equal(outerIssue?.firstNamedChild?.type, "incomplete_syntax");
  for (const { remove, insert, expectedOuter } of [
    { remove: 0, insert: ">", expectedOuter: "<a><select><a>" },
    {
      remove: 0,
      insert: "x</select>y</a>",
      expectedOuter: "<a><select><a>x</select>",
    },
    {
      remove: 1,
      insert: "span",
      expectedOuter: "<a><select><span>x</select>y</a>",
    },
    { remove: 4, insert: "a", expectedOuter: "<a><select><a>x</select>" },
  ]) {
    const start = remove ? before.length : source.length;
    tree.edit({
      startIndex: start,
      oldEndIndex: start + remove,
      newEndIndex: start + insert.length,
      startPosition: { row: 0, column: start },
      oldEndPosition: { row: 0, column: start + remove },
      newEndPosition: { row: 0, column: start + insert.length },
    });
    source = source.slice(0, start) + insert + source.slice(start + remove);
    tree = parser.parse(source, tree);
    const root = tree.rootNode;
    assert.ok(!root.hasError, source);
    assert.deepEqual(
      snapshot(root),
      snapshot(createParser().parse(source).rootNode),
    );
    const outer = root.descendantsOfType("element")[0];
    assert.equal(outer.text, expectedOuter);
    if (insert === ">")
      assert.equal(
        outer.childForFieldName("issue")?.firstNamedChild?.type,
        "invalid_syntax",
      );
  }
});

test("a frameset following the implied body's own end tag becomes the document body", () => {
  const parser = createParser();
  const doctype = "<!doctype html>";
  const frameset = "<frameset><frame></frameset>";
  let tree;
  let oldEnd = doctype.length;
  for (const { prefix, replaces, diagnostics } of [
    { prefix: "</body>", replaces: true, diagnostics: ["<", "x", "<div>"] },
    { prefix: "<body></body>", replaces: false, diagnostics: ["<frameset>"] },
    {
      prefix: "</body> <!--a-->&Tab;",
      replaces: true,
      diagnostics: ["<", "x", "<div>"],
    },
    { prefix: "a</body>", replaces: false, diagnostics: ["<frameset>"] },
    {
      prefix: "</body><div>",
      replaces: true,
      diagnostics: ["<div>", "x", "<div>"],
    },
    { prefix: "</body>", replaces: true, diagnostics: ["<", "x", "<div>"] },
  ]) {
    const end = doctype.length + prefix.length;
    const source = `${doctype}${prefix}${frameset}x<div>`;
    tree?.edit({
      startIndex: doctype.length,
      oldEndIndex: oldEnd,
      newEndIndex: end,
      startPosition: { row: 0, column: doctype.length },
      oldEndPosition: { row: 0, column: oldEnd },
      newEndPosition: { row: 0, column: end },
    });
    oldEnd = end;
    tree = parser.parse(source, tree);
    const root = tree.rootNode;
    assert.ok(!root.hasError, source);
    assert.deepEqual(
      snapshot(root),
      snapshot(createParser().parse(source).rootNode),
      source,
    );
    const html = root.childForFieldName("document_element");
    const body = html?.childForFieldName("body");
    assert.deepEqual(
      root.descendantsOfType("content_after_body").map((n) => n.text),
      diagnostics,
      source,
    );
    if (replaces) {
      assert.equal(body?.text, frameset, source);
      assert.equal(body.startIndex, end);
      const prior = html.namedChildren.find(
        (node) => node.type === "implied_body",
      );
      assert.equal(prior?.childForFieldName("end_tag")?.text, "</body>");
      if (diagnostics[0] === "<") {
        const start = body.childForFieldName("start_tag");
        assert.equal(
          start?.descendantsOfType("content_after_body")[0]?.startIndex,
          end,
        );
      }
    } else {
      assert.equal(body?.text, prefix, source);
      assert.ok(
        root
          .descendantsOfType("unexpected_start_tag")
          .some((node) => node.text === "<frameset>"),
      );
    }
  }
});

test("a replacement frameset can extend html beyond its written end tag", () => {
  const parser = createParser();
  const frameset = "<frameset></frameset>";
  for (const opening of ["", "<html>"]) {
    const prefix = `<!doctype html>${opening}</body></HTML >`;
    let source = prefix;
    let tree = parser.parse(source);
    for (const { tail, replaces, issues } of [
      { tail: `${frameset}x`, replaces: true, issues: ["<", "x"] },
      { tail: " <!--c-->", replaces: false, issues: [] },
      { tail: "<!--<frameset>-->", replaces: false, issues: [] },
      {
        tail: "<style><frameset></style>",
        replaces: false,
        issues: ["<style><frameset></style>"],
      },
      { tail: ` <!--c-->${frameset}x`, replaces: true, issues: ["<", "x"] },
      { tail: `a${frameset}`, replaces: false, issues: ["a"] },
      { tail: `<div>${frameset}x`, replaces: true, issues: ["<div>", "x"] },
      {
        tail: `${frameset}</html>x</html>`,
        replaces: true,
        issues: ["<", "x", "</html>"],
      },
      { tail: "", replaces: false, issues: [] },
    ]) {
      const next = prefix + tail;
      let start = prefix.length;
      while (start < next.length && next[start] === source[start]) start++;
      tree.edit({
        startIndex: start,
        oldEndIndex: source.length,
        newEndIndex: next.length,
        startPosition: { row: 0, column: start },
        oldEndPosition: { row: 0, column: source.length },
        newEndPosition: { row: 0, column: next.length },
      });
      source = next;
      tree = parser.parse(source, tree);
      const root = tree.rootNode;
      assert.ok(!root.hasError, source);
      assert.deepEqual(
        snapshot(root),
        snapshot(createParser().parse(source).rootNode),
        source,
      );
      const html = root.childForFieldName("document_element");
      assert.ok(html);
      const end = html.childForFieldName("end_tag");
      assert.equal(end?.text, "</HTML >");
      assert.equal(end.endIndex, prefix.length);
      const body = html.childForFieldName("body");
      assert.equal(body?.text, replaces ? frameset : "</body>");
      assert.equal(html.childrenForFieldName("body").length, 1);
      assert.equal(
        html.endIndex,
        replaces ? source.indexOf(frameset) + frameset.length : prefix.length,
      );
      assert.deepEqual(
        root.descendantsOfType("content_after_body").map((n) => n.text),
        issues,
        source,
      );
      if (replaces) {
        const prior = html.namedChildren.find(
          (node) => node.type === "implied_body",
        );
        assert.equal(prior?.childForFieldName("end_tag")?.text, "</body>");
      }
    }
  }
});

test("edits inside a frameset that replaces the ended body keep the issue on its start tag", () => {
  for (const { between, resumed } of [
    { between: "", resumed: "<" },
    { between: " <!--c-->", resumed: "<" },
    { between: "<div></div>", resumed: "<div></div>" },
  ]) {
    const parser = createParser();
    const prefix = `<!doctype html></body>${between}<frameset>`;
    let source = `${prefix}a`;
    let tree = parser.parse(source);
    for (const tail of ["ac", "</frameset>", "<frame></frameset>"]) {
      const next = prefix + tail;
      tree.edit({
        startIndex: prefix.length,
        oldEndIndex: source.length,
        newEndIndex: next.length,
        startPosition: { row: 0, column: prefix.length },
        oldEndPosition: { row: 0, column: source.length },
        newEndPosition: { row: 0, column: next.length },
      });
      source = next;
      tree = parser.parse(source, tree);
      const root = tree.rootNode;
      assert.deepEqual(
        snapshot(root),
        snapshot(createParser().parse(source).rootNode),
        source,
      );
      const body = root
        .childForFieldName("document_element")
        ?.childForFieldName("body");
      assert.equal(body?.text, `<frameset>${tail}`, source);
      assert.deepEqual(
        root.descendantsOfType("content_after_body").map((n) => n.text),
        [resumed],
        source,
      );
    }
  }
});

test("successive multiline Unicode edits preserve fields, positions and diagnostics", () => {
  const incremental = createParser();
  let source = "<!doctype html>\r\n<p>海🙂\r\n&amp;</p>";
  let tree = incremental.parse(source);
  function position(text, index) {
    const lines = text.slice(0, index).split("\n");
    return { row: lines.length - 1, column: lines.at(-1).length };
  }
  for (const [before, after] of [
    ["海🙂", "海\n森🙂"],
    ["amp;", "amp"],
    ["amp<", "amp;<"],
    ["海\n森🙂", "海🙂"],
  ]) {
    const start = source.indexOf(before);
    assert.ok(start >= 0, before);
    const end = start + before.length;
    const updated = source.slice(0, start) + after + source.slice(end);
    tree.edit({
      startIndex: start,
      oldEndIndex: end,
      newEndIndex: start + after.length,
      startPosition: position(source, start),
      oldEndPosition: position(source, end),
      newEndPosition: position(updated, start + after.length),
    });
    source = updated;
    tree = incremental.parse(source, tree);
    assert.deepEqual(
      snapshot(tree.rootNode),
      snapshot(createParser().parse(source).rootNode),
    );
  }
});

test("inserting a low surrogate after a lone high surrogate joins the preceding text", () => {
  const parser = createParser();
  const source = "<!doctype html><p>x\uD83D</p>";
  let tree = parser.parse(source);
  assert.deepEqual(
    tree.rootNode
      .descendantsOfType("invalid_encoding")
      .map((n) => [n.startIndex, n.endIndex]),
    [[19, 20]],
  );
  tree.edit({
    startIndex: 20,
    oldEndIndex: 20,
    newEndIndex: 21,
    startPosition: { row: 0, column: 20 },
    oldEndPosition: { row: 0, column: 20 },
    newEndPosition: { row: 0, column: 21 },
  });
  const joined = "<!doctype html><p>x\uD83D\uDE42</p>";
  tree = parser.parse(joined, tree);
  assert.deepEqual(
    snapshot(tree.rootNode),
    snapshot(createParser().parse(joined).rootNode),
  );
  assert.deepEqual(
    tree.rootNode.descendantsOfType("text").map((n) => n.text),
    ["x\uD83D\uDE42"],
  );
  assert.deepEqual(tree.rootNode.descendantsOfType("invalid_encoding"), []);
});

const listItems = 10_000;
const depth = 4_000;
const nameLength = 2_048;
const attributeCount = 4_096;
const longName = `x-${"a".repeat(nameLength)}`;

for (const { name, markup, before, after, nodeType, expectedCount } of [
  {
    name: "a long list retains its items when an explicit end tag is inserted and removed",
    markup: `<ul>${"<li>x".repeat(listItems / 2)}<li>!${"<li>x".repeat(listItems / 2 - 1)}</ul>`,
    before: "!",
    after: "!</li>",
    nodeType: "element",
    expectedCount: listItems + 1,
  },
  {
    name: "deeply nested elements survive editing and restoring their innermost text",
    markup: `${"<div>".repeat(depth)}!${"</div>".repeat(depth)}`,
    before: "!",
    after: "y",
    nodeType: "element",
    expectedCount: depth,
  },
  {
    name: "long matching custom tag names survive editing and restoring their text",
    markup: `<${longName}>!</${longName}>`,
    before: "!",
    after: "y",
    nodeType: "tag_name",
    expectedCount: 2,
  },
  {
    name: "a duplicate attribute in a long tag survives editing and restoring its value",
    markup: `<img id ${Array.from({ length: attributeCount - 2 }, (_, i) => `n${i}`).join(" ")} ID="!">`,
    before: "!",
    after: "y",
    nodeType: "duplicate_attribute",
    expectedCount: 1,
  },
]) {
  test(name, () => {
    const parser = createParser();
    let source = `<!doctype html>${markup}`;
    const index = source.lastIndexOf(before);
    let tree = parser.parse(source);
    for (const [removed, inserted] of [
      [before, after],
      [after, before],
    ]) {
      tree.edit({
        startIndex: index,
        oldEndIndex: index + removed.length,
        newEndIndex: index + inserted.length,
        startPosition: { row: 0, column: index },
        oldEndPosition: { row: 0, column: index + removed.length },
        newEndPosition: { row: 0, column: index + inserted.length },
      });
      source =
        source.slice(0, index) +
        inserted +
        source.slice(index + removed.length);
      tree = parser.parse(source, tree);
      const root = tree.rootNode;
      assert.ok(!root.hasError);
      assert.equal(root.endIndex, source.length);
      assert.equal(root.descendantForIndex(index).text, inserted[0]);
      assert.equal(root.descendantsOfType(nodeType).length, expectedCount);
      assert.equal(
        root.toString(),
        createParser().parse(source).rootNode.toString(),
      );
    }
  });
}
