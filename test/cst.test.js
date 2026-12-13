import assert from "node:assert/strict";
import { mkdtempSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { test } from "node:test";
import language from "@konomanoasa/tree-sitter-html";
import { buildParser, runTreeSitter } from "../scripts/tree-sitter.js";
import { createParser } from "./support/parser.js";

function createUtf8Parser(t) {
  const directory = mkdtempSync(join(tmpdir(), "html-cst-"));
  t.after(() => rmSync(directory, { recursive: true, force: true }));
  const library = join(
    directory,
    process.platform === "win32" ? "html.dll" : "html.so",
  );
  buildParser(library);
  const file = join(directory, "input.html");
  return (bytes, edit = "") => {
    writeFileSync(file, bytes);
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
      ...(edit ? ["--edits", edit] : []),
    ]);
    assert.ifError(result.error);
    assert.equal(result.status, 0, result.stderr);
    return result.stdout;
  };
}

function syntaxIssues(cst) {
  return Array.from(
    cst.matchAll(
      /^0:([0-9]+) +- 0:([0-9]+) +(incomplete_syntax|invalid_syntax)\n0:[0-9]+ +- 0:[0-9]+ +([a-z_]+)/gm,
    ),
    ([, from, to, kind, reason]) => [Number(from), Number(to), kind, reason],
  );
}

test("UTF-8 byte ranges retain a leading BOM, CRLF, and distinct malformed bytes", (t) => {
  const parse = createUtf8Parser(t);
  const cst = parse(
    Buffer.concat([
      Buffer.from("\uFEFF<!doctype html>\r\n<p>é"),
      Buffer.from([255, 0]),
      Buffer.from("B</p>"),
    ]),
  );
  assert.match(cst, /^0:3 +. 1:12 +document$/m);
  assert.match(cst, /^0:18 +. 1:0 +text$/m);
  assert.match(cst, /^1:3 +. 1:5 +text `é`$/m);
  assert.match(cst, /^1:5 +. 1:6 +invalid_encoding /m);
  assert.match(cst, /^1:6 +. 1:7 +unexpected_null_character /m);
  assert.match(cst, /^1:7 +. 1:8 +text `B`$/m);
});

test("processing instruction issues cover the offending UTF-8 character or the EOF position", (t) => {
  const parse = createUtf8Parser(t);
  const first = "invalid_first_character_of_processing_instruction_target";
  const later = "invalid_processing_instruction_target";
  const eof = "eof_in_processing_instruction";
  const prefix = "<!doctype html>";
  for (const { input, reason, at, width, sourceIssue } of [
    { input: "<?>", reason: first, at: 2, width: 1 },
    { input: "<??>", reason: first, at: 2, width: 1 },
    { input: "<?1x>", reason: first, at: 2, width: 1 },
    { input: "<?é?>", reason: first, at: 2, width: 2 },
    { input: "<?𐀀x>", reason: first, at: 2, width: 4 },
    { input: "<? x>", reason: first, at: 2, width: 1 },
    {
      input: "<?\0>",
      reason: first,
      at: 2,
      width: 1,
      sourceIssue: "unexpected_null_character",
    },
    { input: "<?a!xyz>", reason: later, at: 3, width: 1 },
    { input: "<?a-é?>", reason: later, at: 4, width: 2 },
    {
      input: "<?a\uFDD0>",
      reason: later,
      at: 3,
      width: 3,
      sourceIssue: "noncharacter_in_input_stream",
    },
    { input: "<?", reason: eof, at: 2, width: 0 },
    { input: "<?abc", reason: eof, at: 5, width: 0 },
    { input: "<?x?", reason: eof, at: 4, width: 0 },
    { input: "<?abc data?", reason: eof, at: 11, width: 0 },
    { input: "<?x data??", reason: eof, at: 10, width: 0 },
    {
      input: "<?XML?>",
      reason: "disallowed_processing_instruction_target",
      at: 2,
      width: 3,
    },
    {
      input: Buffer.from([60, 63, 0xe3, 0x81, 62]),
      reason: "invalid_encoding",
      at: 2,
      width: 2,
    },
    {
      input: Buffer.from([60, 63, 97, 0xe3, 0x81, 62]),
      reason: "invalid_encoding",
      at: 3,
      width: 2,
    },
  ]) {
    const cst = parse(Buffer.concat([Buffer.from(prefix), Buffer.from(input)]));
    const from = prefix.length + at;
    const outcome = reason === eof ? "incomplete_syntax" : "invalid_syntax";
    const expected = [[from, from + width, outcome, reason]];
    if (sourceIssue)
      expected.push([from, from + width, "invalid_syntax", sourceIssue]);
    assert.deepEqual(syntaxIssues(cst), expected, String(input));
  }
  const newline = parse(Buffer.from("<?\r\nx>"));
  assert.match(
    newline,
    /^0:2 +- 1:0 +invalid_first_character_of_processing_instruction_target/m,
  );
  assert.match(newline, /^1:0 +- 1:1 +comment_text `x`/m);
});

test("malformed UTF-8 preserves document sections", (t) => {
  const parse = createUtf8Parser(t);
  const doctype = "<!doctype html>";
  const truncated = Buffer.from([0xe3, 0x81]);
  const eof = parse(truncated);
  assert.match(eof, /document\n[^\n]+issue: syntax_issue/);
  assert.match(eof, /^0:0 +- 0:2 +invalid_encoding /m);
  assert.match(eof, /^0:2 +- 0:2 +incomplete_syntax\n[^\n]+missing_doctype$/m);
  assert.equal(
    parse(truncated, `2 0 ${doctype}`),
    parse(Buffer.concat([truncated, Buffer.from(doctype)])),
  );
  for (const [before, after, replacementIssue] of [
    ["", doctype, "misplaced_doctype"],
    [doctype, "<html></html>", "unexpected_start_tag"],
    [`${doctype}<html>`, "<head></head>", "unexpected_start_tag"],
    [`${doctype}<head>`, "</head>", "unexpected_end_tag"],

    [
      `${doctype}<table><colgroup>`,
      "</colgroup></table>",
      "unexpected_end_tag",
    ],
  ]) {
    const start = Buffer.byteLength(before);
    const bytes = Buffer.concat([
      Buffer.from(before),
      Buffer.from([0xff]),
      Buffer.from(after),
    ]);
    const cst = parse(bytes);
    assert.equal(cst.match(/issue: syntax_issue/g)?.length, 1, before + after);
    assert.match(
      cst,
      new RegExp(`^0:${start} +- 0:${start + 1} +invalid_encoding `, "m"),
    );
    const replacement = parse(Buffer.from(`${before}�${after}`));
    assert.ok(replacement.includes(replacementIssue), before + after);
    assert.equal(parse(bytes, `${start} 1 �`), replacement);
  }
});

test("table text uses decoded characters on both sides of malformed UTF-8", (t) => {
  const parse = createUtf8Parser(t);
  const start = Buffer.from("<!doctype html><table> ");
  const bad = Buffer.concat([start, Buffer.from([0xff, 0xff])]);
  const encoding = [23, 25, "invalid_syntax", "invalid_encoding"];
  const blank = Buffer.concat([bad, Buffer.from(" &Tab;</table>")]);
  assert.deepEqual(syntaxIssues(parse(blank)), [encoding]);
  const mixed = parse(Buffer.concat([bad, Buffer.from(" x</table>")]));
  assert.deepEqual(syntaxIssues(mixed), [encoding]);
  assert.equal(parse(blank, "26 5 x"), mixed);
  const prefix = Buffer.concat([bad, Buffer.from(" &Tab")]);
  assert.deepEqual(syntaxIssues(parse(prefix)), [
    encoding,
    [30, 30, "incomplete_syntax", "missing_end_tag"],
  ]);
  assert.equal(parse(prefix, "30 0 ;</table>"), parse(blank));
});

test("malformed UTF-8 preserves the document tail until the next decoded content", (t) => {
  const parse = createUtf8Parser(t);
  const issues = (cst) =>
    Array.from(
      cst.matchAll(
        /^0:([0-9]+) +- 0:([0-9]+) +(invalid_encoding|content_after_body)/gm,
      ),
      ([, start, end, reason]) => [reason, Number(start), Number(end)],
    );
  for (const section of [
    "<body></body>",
    "<body></body></html>",
    "<body><div></body>",
    "<body><div></html>",
  ]) {
    const prefix = Buffer.from(`<!doctype html>${section}`);
    const bad = Buffer.concat([prefix, Buffer.from([0xff])]);
    const encoding = ["invalid_encoding", prefix.length, bad.length];
    assert.deepEqual(issues(parse(bad)), [encoding], section);
    for (const tail of ["x", " <!--c-->&Tab;x"]) {
      const bytes = Buffer.concat([bad, Buffer.from(tail)]);
      const fresh = parse(bytes);
      assert.deepEqual(
        issues(fresh),
        [encoding, ["content_after_body", bytes.length - 1, bytes.length]],
        section,
      );
      assert.equal(parse(bad, `${bad.length} 0 ${tail}`), fresh, section);
    }
    const replacement = parse(Buffer.concat([prefix, Buffer.from("�")]));
    assert.deepEqual(
      issues(replacement),
      [["content_after_body", prefix.length, prefix.length + 3]],
      section,
    );
    assert.equal(parse(bad, `${prefix.length} 1 �`), replacement, section);
  }
});

test("a UTF-8 edit after the first byte of a character updates decisions on its decoding", (t) => {
  const parse = createUtf8Parser(t);
  for (const { before, edit, after, expected } of [
    {
      before: Buffer.from([0xef, 0xbf, 0xbe]),
      edit: "1 2",
      after: Buffer.from([0xef]),
      expected: [
        [0, 1, "invalid_syntax", "invalid_encoding"],
        [1, 1, "incomplete_syntax", "missing_doctype"],
      ],
    },
    {
      before: Buffer.from("<!doctype html><head>\uFDD0</head>"),
      edit: "22 1",
      after: Buffer.concat([
        Buffer.from("<!doctype html><head>"),
        Buffer.from([0xef, 0x90]),
        Buffer.from("</head>"),
      ]),
      expected: [[21, 23, "invalid_syntax", "invalid_encoding"]],
    },
    {
      before: Buffer.from("<!doctype html><table> \u00A0</table>"),
      edit: "24 1",
      after: Buffer.concat([
        Buffer.from("<!doctype html><table> "),
        Buffer.from([0xc2]),
        Buffer.from("</table>"),
      ]),
      expected: [[23, 24, "invalid_syntax", "invalid_encoding"]],
    },
  ]) {
    const fresh = parse(after);
    assert.deepEqual(syntaxIssues(fresh), expected, edit);
    assert.equal(parse(before, edit), fresh, edit);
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

test("literal ampersands are separate text leaves in content, RCDATA, attribute values and document tails", () => {
  for (const [before, after, type] of [
    ["<b>", "</b>", "text"],
    ["<title>", "</title>", "text"],
    ["<b a='", "'></b>", "attribute_text"],
    ["<b a=", "></b>", "attribute_text"],
    ["</body>", "", "text"],
  ]) {
    const source = `<!doctype html>${before}&x&${after}`;
    const root = createParser().parse(source).rootNode;
    assert.deepEqual(
      root.descendantsOfType(type).map((n) => [n.text, n.childCount]),
      [
        ["&", 0],
        ["x", 0],
        ["&", 0],
      ],
      source,
    );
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
