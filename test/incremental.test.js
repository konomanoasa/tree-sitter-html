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

for (const { name, initial, edits } of [
  {
    name: "changing a template's first child selects and restores the following row's owner",
    initial:
      "<template><span></span><template><col></template><tr></tr></template>",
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

test("changing a hidden input to text and back switches the body field and frameset diagnostics", () => {
  const parser = createParser();
  const prefix = "<!doctype html><html><input type=";
  const frameset = "<frameset></frameset>";
  const start = prefix.length;
  let oldEnd = start;
  let tree;
  for (const value of ["hidden", "text", "hidden"]) {
    const end = start + value.length;
    const source = `${prefix}${value}>${frameset}</html>`;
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
