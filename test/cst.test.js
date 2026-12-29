import assert from "node:assert/strict";
import { test } from "node:test";
import language from "@konomanoasa/tree-sitter-html";
import { createParser } from "./support/parser.js";

test("anonymous HTML symbols contain only visible ASCII characters", () => {
  for (const { type, named } of language.nodeTypeInfo) {
    if (!named) assert.match(type, /^[!-~]+$/);
  }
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
    "<form><div></form></body></html></div>",
    "<p></body><!--c--></html>x</p>",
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
