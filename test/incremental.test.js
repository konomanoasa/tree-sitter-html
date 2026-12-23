import assert from "node:assert/strict";
import { test } from "node:test";
import { createParser } from "./support/parser.js";

function snapshot(node) {
  return [
    node.type,
    node.isNamed,
    node.isMissing,
    node.startIndex,
    node.endIndex,
    node.startPosition,
    node.endPosition,
    node.children.map((child, index) => [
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
  for (const {
    startIndex,
    deleteCount = 0,
    insert,
    reason,
    text = "",
    rest = "",
  } of [
    { startIndex: 2, insert: ">", reason: first, text: ">" },
    { startIndex: 2, insert: "?", reason: first, text: "?" },
    {
      startIndex: 2,
      deleteCount: 1,
      insert: "1x",
      reason: first,
      text: "1",
      rest: "x",
    },
    { startIndex: 2, deleteCount: 1, insert: "_", reason: null },
    { startIndex: 3, insert: "!", reason: later, text: "!", rest: "x" },
    {
      startIndex: 2,
      deleteCount: 2,
      insert: "é",
      reason: first,
      text: "é",
      rest: "x",
    },
    { startIndex: 2, deleteCount: 3, insert: "", reason: eof },
  ]) {
    tree.edit({
      startIndex,
      oldEndIndex: startIndex + deleteCount,
      newEndIndex: startIndex + insert.length,
      startPosition: { row: 0, column: startIndex },
      oldEndPosition: { row: 0, column: startIndex + deleteCount },
      newEndPosition: { row: 0, column: startIndex + insert.length },
    });
    source =
      source.slice(0, startIndex) +
      insert +
      source.slice(startIndex + deleteCount);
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
  for (const { deleteCount = 0, insert = "", expected } of [
    { insert: "<!-", expected: [missing] },
    { insert: "-x", expected: [escaped, missing] },
    { insert: "-->", expected: [missing] },
    { insert: "</script>", expected: [] },
    { deleteCount: "</script>".length, expected: [missing] },
    { deleteCount: "-->".length, expected: [escaped, missing] },
    {
      insert: "<ScRiPt>\0",
      expected: ["unexpected_null_character", escaped, missing],
    },
    {
      insert: "</script>",
      expected: ["unexpected_null_character", escaped, missing],
    },
    { insert: "</script>", expected: ["unexpected_null_character"] },
  ]) {
    const start = source.length - deleteCount;
    const next = source.slice(0, start) + insert;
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

test("changing the initial DOCTYPE preserves the following element boundaries", () => {
  const parser = createParser();
  const body = "<p>x<table></table>y";
  let tree = parser.parse(body);
  let previous = 0;
  for (const declaration of [
    "<!doctype html>",
    "<!doctype other>",
    '<!doctype html PUBLIC "old">',
    "",
  ]) {
    const length = declaration.length;
    tree.edit({
      startIndex: 0,
      oldEndIndex: previous,
      newEndIndex: length,
      startPosition: { row: 0, column: 0 },
      oldEndPosition: { row: 0, column: previous },
      newEndPosition: { row: 0, column: length },
    });
    previous = length;
    const source = declaration + body;
    tree = parser.parse(source, tree);
    assert.deepEqual(
      snapshot(tree.rootNode),
      snapshot(createParser().parse(source).rootNode),
    );
    assert.deepEqual(
      tree.rootNode.descendantsOfType("element").map((n) => n.text),
      ["<p>x", "<table></table>"],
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

    ["<h1><b>x", "</H", "unexpected_end_tag", "1>"],
    ["<h1>x", "</H2", "unexpected_end_tag", ""],
    ["<div><b>x", "</div", "missing_end_tag", "-other></b></div>"],
    ["<body>", "<body", "unexpected_start_tag", "-other>"],
    ["<div><template><b>", "</di", "unexpected_end_tag", "v>"],
    ["<dialog></dialog><b>", "</dia", "unexpected_end_tag", ""],
    ["<table><colgroup>", "</colg", "unexpected_end_tag", "roup>"],
    ["<table>", "<th", "missing_row_start_tag", "ead>"],
    ["<body></body>", "</h", "unexpected_end_tag", "tml>"],
    ["<html><body></body></html>", "</h", "unexpected_end_tag", ""],
    ["<body></body>", "<ht", "content_after_body", "ml>"],
    ["<html><body></body></html>", "<B", "content_after_body", "ody>"],
    ["<body></body>", "<htm-", "content_after_body", ""],
    [
      `<${longName}-end><b>`,
      `</${longName.toUpperCase()}`,
      "unexpected_end_tag",
      "-end>",
    ],
    [
      `<${longName}-end><section>`,
      `</${longName}`,
      "unexpected_end_tag",
      "-end>",
    ],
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
        if (reason === "content_after_body") issueEnd = start + 1;
        if (before.endsWith("<") || before.endsWith("</")) issueEnd = end;
        assert.equal(issue.endIndex, issueEnd, source);
      }
    }
  }
});

function replaceCharacter(tree, index) {
  tree.edit({
    startIndex: index,
    oldEndIndex: index + 1,
    newEndIndex: index + 1,
    startPosition: { row: 0, column: index },
    oldEndPosition: { row: 0, column: index + 1 },
    newEndPosition: { row: 0, column: index + 1 },
  });
}

test("renaming an arbitrary ancestor updates the outcome on the final closing name", () => {
  const parser = createParser();
  const source = "<x-first><b></x-f";
  const index = source.indexOf("first");
  let tree = parser.parse(source);
  for (const letter of ["t", "f"]) {
    replaceCharacter(tree, index);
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

test("a text edit inside a custom element reads only its local input", () => {
  const parser = createParser();
  const rowsPerSide = 256;
  const chunkLength = 512;
  const rows = "<div>text</div>".repeat(rowsPerSide);
  const left = `<x-app>${rows}<p>`;
  const right = `</p>${rows}</x-app>`;
  const old = parser.parse(`${left}A${right}`);
  const source = `${left}B${right}`;
  const index = left.length;
  replaceCharacter(old, index);
  const reads = [];
  const tree = parser.parse((offset) => {
    reads.push(offset);
    return source.slice(offset, offset + chunkLength);
  }, old);
  assert.ok(reads.length > 0);
  assert.ok(
    reads.every((offset) => Math.abs(offset - index) < chunkLength),
    `read offsets ${reads} for edit at ${index}`,
  );
  assert.deepEqual(
    snapshot(tree.rootNode),
    snapshot(createParser().parse(source).rootNode),
  );
});

const nameStorageBytes = 128;
const metadataBytesPerName = 2;
const innerNameBytes =
  nameStorageBytes - "x-app".length - 2 * metadataBytesPerName;
const nestedStart = `<x-app><${"x-".padEnd(innerNameBytes, "a")}`;
for (const { name, initial, edits } of [
  {
    name: "lengthening and shortening an arbitrary opening crosses the name storage boundary",
    initial: `${nestedStart}><span></x-app><x-next></x-next>`,
    edits: [
      { offset: nestedStart.length, deleteCount: 0, insert: "z" },
      { offset: nestedStart.length, deleteCount: 1, insert: "" },
    ],
  },
  {
    name: "adding and removing an inline element keeps the table inside or after the paragraph",
    initial: "<p>x<table></table></b></p>",
    edits: [
      { offset: 3, deleteCount: 0, insert: "<b>" },
      { offset: 3, deleteCount: 3, insert: "" },
    ],
  },
  {
    name: "repairing a missing row and undoing the repair",
    initial: "<table>x<td>y<td>z</table>",
    edits: [
      { offset: 8, deleteCount: 0, insert: "<tr>" },
      { offset: 8, deleteCount: 4, insert: "" },
    ],
  },
  {
    name: "editing the first content after an explicit body end changes the issue owner",
    initial: "</body>&Tab;<div></div>",
    edits: [
      { offset: 7, deleteCount: 5, insert: "x" },
      { offset: 7, deleteCount: 1, insert: "&Tab;" },
    ],
  },
  {
    name: "renaming the inner heading changes whether its closing name has an issue",
    initial: "<h1><div><h2>x</h1>y</div></h3>",
    edits: [
      { offset: 11, deleteCount: 1, insert: "1" },
      { offset: 11, deleteCount: 1, insert: "2" },
    ],
  },
  {
    name: "adding and removing the first list item's closing tag",
    initial: "<ul><li>A<li>B</ul>",
    edits: [
      { offset: 9, deleteCount: 0, insert: "</li>" },
      { offset: 9, deleteCount: 5, insert: "" },
    ],
  },
  {
    name: "removing and restoring a duplicate attribute",
    initial: "<div id=a id=b></div>",
    edits: [
      { offset: 10, deleteCount: 2, insert: "class" },
      { offset: 10, deleteCount: 5, insert: "ID" },
    ],
  },
  {
    name: "splitting and rejoining a misplaced DOCTYPE changes its declaration kind",
    initial: "x<!DoCtYpE html>",
    edits: [
      { offset: 3, deleteCount: 0, insert: " " },
      { offset: 3, deleteCount: 1, insert: "" },
    ],
  },
  {
    name: "editing a foreign declaration and its closing brackets restores CDATA and the self-closing child",
    initial: "<svg><![CDATA[x]]><a/></svg>",
    edits: [
      { offset: 8, deleteCount: 1, insert: "c" },
      { offset: 8, deleteCount: 1, insert: "C" },
      { offset: 15, deleteCount: 1, insert: "" },
      { offset: 15, deleteCount: 0, insert: "]" },
      { offset: 21, deleteCount: 0, insert: " " },
      { offset: 21, deleteCount: 1, insert: "" },
    ],
  },
  {
    name: "changing the overlap between a nested opener and the comment close moves both boundaries",
    initial: "<!--x<!--!>",
    edits: [
      { offset: 9, deleteCount: 1, insert: "-" },
      { offset: 9, deleteCount: 0, insert: "-" },
      { offset: 9, deleteCount: 2, insert: "!" },
    ],
  },
  {
    name: "completing and removing a named reference splits and rejoins literal text",
    initial: "<p>abc&am bar</p>",
    edits: [
      { offset: 9, deleteCount: 0, insert: "p;" },
      { offset: 9, deleteCount: 2, insert: "" },
    ],
  },
  {
    name: "editing numeric reference prefixes in an attribute and text preserves the digit fields",
    initial: "<p a=&#65;>&#x41;</p>",
    edits: [
      { offset: 13, deleteCount: 1, insert: "" },
      { offset: 13, deleteCount: 0, insert: "X" },
      { offset: 7, deleteCount: 0, insert: "x" },
      { offset: 6, deleteCount: 1, insert: "" },
      { offset: 6, deleteCount: 1, insert: "#" },
    ],
  },
  {
    name: "editing processing instruction whitespace and question marks repairs the two data issues independently",
    initial: "<?x?>",
    edits: [
      { offset: 3, deleteCount: 0, insert: "?" },
      { offset: 3, deleteCount: 0, insert: " " },
      { offset: 5, deleteCount: 0, insert: "y" },
      { offset: 3, deleteCount: 1, insert: "" },
      { offset: 3, deleteCount: 2, insert: "" },
    ],
  },
  {
    name: "exposing a closing tag inside a comment and restoring its owner",
    initial: "<x-a><x-b><!--</x-a>--></x-b></x-a></x-a>",
    edits: [
      { offset: 10, deleteCount: 4, insert: "" },
      { offset: 10, deleteCount: 0, insert: "<!--" },
    ],
  },
  {
    name: "renaming both copies of a custom tag",
    initial: "<x-one>text</x-one>",
    edits: [
      { offset: 3, deleteCount: 3, insert: "two" },
      { offset: 15, deleteCount: 3, insert: "two" },
    ],
  },
  {
    name: "switching between RCDATA and RAWTEXT and repairing the end tag",
    initial: "<style>&amp;</style>",
    edits: [
      { offset: 1, deleteCount: 5, insert: "textarea" },
      { offset: 17, deleteCount: 5, insert: "textarea" },
      { offset: 1, deleteCount: 8, insert: "style" },
      { offset: 14, deleteCount: 8, insert: "style" },
    ],
  },
  {
    name: "repairing a quoted attribute and restoring its following element",
    initial: '<div title="x"><br></div>',
    edits: [
      { offset: 13, deleteCount: 1, insert: "" },
      { offset: 13, deleteCount: 0, insert: '"' },
    ],
  },
  {
    name: "editing a script escape changes which end tag terminates its text",
    initial: "<script><!--><script></script><p>X</p>",
    edits: [
      { offset: 12, deleteCount: 0, insert: "x" },
      { offset: 12, deleteCount: 1, insert: "-" },
      { offset: 12, deleteCount: 1, insert: "" },
    ],
  },
  {
    name: "renaming image to img and back changes the element boundary",
    initial: "<image src=x><p>y</p>",
    edits: [
      { offset: 1, deleteCount: 5, insert: "img" },
      { offset: 1, deleteCount: 3, insert: "image" },
    ],
  },
  {
    name: "changing a foreign integration encoding around its child",
    initial:
      '<math><annotation-xml encoding="text/html"><image/><br></annotation-xml></math>',
    edits: [
      { offset: 32, deleteCount: 9, insert: "text/xml" },
      { offset: 32, deleteCount: 8, insert: "text/html" },
    ],
  },
  {
    name: "changing an unrelated custom closing name into an ancestor and back",
    initial: "<x-a><x-b>X</x-q>Y</x-b></x-a>",
    edits: [
      { offset: 15, deleteCount: 1, insert: "a" },
      { offset: 15, deleteCount: 1, insert: "q" },
    ],
  },
  {
    name: "an inserted template ends at the first closing div",
    initial: "<div><span></div>x</span></template></div>",
    edits: [
      { offset: 5, deleteCount: 0, insert: "<template>" },
      { offset: 5, deleteCount: 10, insert: "" },
    ],
  },
  {
    name: "an inserted table cell ends with the outer div",
    initial: "<div><span></div>x</span></td></tr></table></div>",
    edits: [
      { offset: 5, deleteCount: 0, insert: "<table><tr><td>" },
      { offset: 5, deleteCount: 15, insert: "" },
    ],
  },
  {
    name: "entering and leaving HTML integration preserves template matching",
    initial: "<template><svg><template></template></svg></template>",
    edits: [
      { offset: 25, deleteCount: 0, insert: "<foreignObject><span>" },
      { offset: 25, deleteCount: 21, insert: "" },
    ],
  },
  {
    name: "an inserted section ends at a custom ancestor end",
    initial: "<x-a><x-b></x-a>x</x-b></section></x-a>",
    edits: [
      { offset: 5, deleteCount: 0, insert: "<section>" },
      { offset: 5, deleteCount: 9, insert: "" },
    ],
  },
  {
    name: "inserting and removing a table cell end before an omitted row and group end",
    initial: "<table><thead><tr><th>A<tbody><tr><td>B</table>",
    edits: [
      { offset: 23, deleteCount: 0, insert: "</th>" },
      { offset: 23, deleteCount: 5, insert: "" },
    ],
  },
  {
    name: "changing a column to a row merges the implied table groups and undoing it splits them",
    initial: "<table><col><tr><td>x</table>",
    edits: [
      { offset: 8, deleteCount: 3, insert: "tr" },
      { offset: 8, deleteCount: 2, insert: "col" },
    ],
  },
  {
    name: "editing a whitespace reference closes and reopens its column group",
    initial: "<table><colgroup>&#32;<col></table>",
    edits: [
      { offset: 19, deleteCount: 2, insert: "65" },
      { offset: 19, deleteCount: 2, insert: "32" },
    ],
  },
  {
    name: "repairing adjacent duplicate attributes on an end tag and undoing the repair",
    initial: '<div>A</div/id="a"ID=b />B',
    edits: [
      { offset: 18, deleteCount: 2, insert: " class" },
      { offset: 18, deleteCount: 6, insert: "ID" },
    ],
  },
  {
    name: "renaming a paragraph parent into and out of a custom element name",
    initial: "<xy><p>A</xy>",
    edits: [
      { offset: 2, deleteCount: 0, insert: "-" },
      { offset: 12, deleteCount: 0, insert: "-" },
      { offset: 12, deleteCount: 1, insert: "" },
      { offset: 2, deleteCount: 1, insert: "" },
    ],
  },
]) {
  test(name, () => {
    const incremental = createParser();
    let source = prefix + initial + suffix;
    let tree = incremental.parse(source);
    assert.ok(!tree.rootNode.hasError);
    for (const { offset, deleteCount, insert } of edits) {
      const index = prefix.length + offset;
      const end = index + deleteCount;
      const newEnd = index + insert.length;
      tree.edit({
        startIndex: index,
        oldEndIndex: end,
        newEndIndex: newEnd,
        startPosition: { row: 0, column: index },
        oldEndPosition: { row: 0, column: end },
        newEndPosition: { row: 0, column: newEnd },
      });
      source = source.slice(0, index) + insert + source.slice(end);
      tree = incremental.parse(source, tree);
      assert.ok(!tree.rootNode.hasError, source);
      assert.deepEqual(
        snapshot(tree.rootNode),
        snapshot(createParser().parse(source).rootNode),
      );
    }
  });
}

test("successive multiline Unicode edits preserve fields, positions and diagnostics", () => {
  const incremental = createParser();
  let source = "<!doctype html>\r\n<p>海🙂\r\n&amp;</p>";
  let tree = incremental.parse(source);
  function point(source, index) {
    const lines = source.slice(0, index).split("\n");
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
      startPosition: point(source, start),
      oldEndPosition: point(source, end),
      newEndPosition: point(updated, start + after.length),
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
