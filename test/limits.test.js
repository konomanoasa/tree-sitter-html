import assert from "node:assert/strict";
import { test } from "node:test";
import { createParser, longPrefix } from "./support/parser.js";

test("names with long common prefixes compare in full", () => {
  const tag = `x-long-${longPrefix}`;
  const doc = createParser().parse(
    `<${tag} ${longPrefix}x ${longPrefix}y ${longPrefix}x></${tag}>`,
  ).rootNode;
  assert.ok(!doc.hasError);
  assert.deepEqual(
    doc.descendantsOfType("duplicate_attribute").map((n) => n.text),
    [`${longPrefix}x`],
  );
});

test("start and end tags retain duplicate attribute ranges across scanner windows", () => {
  const flagsPerWindow = 1024;
  for (const attributes of [
    flagsPerWindow - 1,
    flagsPerWindow,
    flagsPerWindow + 1,
    2 * flagsPerWindow + 1,
  ]) {
    const names = Array.from({ length: attributes }, (_, i) => `n${i}`);
    names[1] = "n0";
    names[names.length - 1] = "N0";
    for (const prefix of ["<!doctype html><img ", "<!doctype html><p></p/"]) {
      const root = createParser().parse(
        `${prefix}${names.join(" ")}>`,
      ).rootNode;
      assert.ok(!root.hasError);
      assert.equal(root.descendantsOfType("attribute").length, attributes);
      assert.deepEqual(
        root
          .descendantsOfType("duplicate_attribute")
          .map((n) => [n.text, n.startIndex]),
        [
          ["n0", prefix.length + 3],
          ["N0", root.endIndex - 3],
        ],
      );
    }
  }
});

test("unmatched closing names with long common prefixes leave the element open", () => {
  for (const length of [63, 64, 65, 129]) {
    const prefix = `x-${"a".repeat(length)}`;
    const root = createParser().parse(
      `<!doctype html><${prefix}x>a</${prefix}y>b</${prefix}X>`,
    ).rootNode;
    assert.ok(!root.hasError);
    const element = root.descendantsOfType("element")[0];
    assert.equal(element.childForFieldName("end_tag")?.text, `</${prefix}X>`);
    assert.deepEqual(
      element.descendantsOfType("unexpected_end_tag").map((n) => n.text),
      [`</${prefix}y>`],
    );
    assert.deepEqual(
      element.descendantsOfType("text").map((n) => n.text),
      ["a", "b"],
    );
  }
});

test("refilling a closing plan preserves missing ends at an ancestor and later siblings", () => {
  const depth = 1200;
  const longNameBytes = 256;
  const overflow = "x-".padEnd(longNameBytes, "a");
  const nested = `<${overflow}>${"<x-a>".repeat(depth)}`;
  const closes = Array.from(
    { length: depth },
    (_, i) => `</x-a>${"</x-q>".repeat(i % 3)}`,
  ).join("");
  const prefix = `<x-root>${nested}text${closes}`;
  const root = createParser().parse(
    `${prefix}</x-root><x-tail></x-tail>`,
  ).rootNode;
  assert.ok(!root.hasError);
  assert.deepEqual(
    root.descendantsOfType("missing_end_tag").map((n) => n.startIndex),
    [prefix.length],
  );
  assert.equal(root.descendantsOfType("unexpected_end_tag").length, depth);
  const elements = root.descendantsOfType("element");
  assert.equal(
    elements[0]?.childForFieldName("end_tag")?.startIndex,
    prefix.length,
  );
  assert.equal(elements.at(-1)?.text, "<x-tail></x-tail>");
});
