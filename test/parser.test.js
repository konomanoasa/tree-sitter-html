import assert from "node:assert/strict";
import { test } from "node:test";
import { createParser } from "./support/parser.js";

test("an empty or unfinished tag name at EOF can still become permitted content", () => {
  const parser = createParser();
  for (const [before, opener, reason, completion] of [
    ["<head><noscript>", "<", "missing_end_tag", "link></noscript>"],
    ["<head><noscript>", "</", "missing_end_tag", "noscript>"],
    ["<body></body>", "</", "content_after_body", "html>"],
    ["<html><body></body></html>", "<", "content_after_body", "!---->"],
    ["</body>", "<frame", "unexpected_start_tag", "set>"],
    ["</body></html>", "<frame", "unexpected_start_tag", "set>"],
    ["</body>", "<body", "unexpected_start_tag", "-x>"],
  ]) {
    for (const tail of ["", completion]) {
      const input = before + opener + tail;
      const root = parser.parse(input).rootNode;
      assert.ok(!root.hasError, input);
      assert.deepEqual(
        root
          .descendantsOfType(reason)
          .filter((node) => node.startIndex === before.length)
          .map((node) => node.parent?.type),
        tail ? [] : ["incomplete_syntax"],
        input,
      );
    }
  }
});

test("declaration and DOCTYPE prefixes are incomplete only while an EOF append can finish them", () => {
  const parser = createParser();
  for (const [before, word, reason] of [
    ["<!", "--", "incorrectly_opened_comment"],
    ["<!", "DoCtYpE", "incorrectly_opened_comment"],
    ["<svg><!", "[CDATA[", "incorrectly_opened_comment"],
    ["<!doctype ", "hTmL", "invalid_doctype_name"],
    ["<!doctype html ", "PuBLiC", "invalid_sequence_after_doctype_name"],
    ["<!doctype html ", "SyStEm", "invalid_sequence_after_doctype_name"],
  ]) {
    for (let end = 1; end < word.length; end++) {
      const source = before + word.slice(0, end);
      for (const [suffix, outcome] of [
        ["", "incomplete_syntax"],
        ["x", "invalid_syntax"],
        [">", "invalid_syntax"],
        [word.slice(end), undefined],
      ]) {
        const input = source + suffix;
        const root = parser.parse(input).rootNode;
        assert.ok(!root.hasError, input);
        assert.equal(
          root.descendantsOfType(reason)[0]?.parent?.type,
          outcome,
          input,
        );
      }
    }
  }
  for (const [input, outcome] of [
    ["<!", "incomplete_syntax"],
    ["<![CDATA", "invalid_syntax"],
  ]) {
    const reason = parser
      .parse(input)
      .rootNode.descendantsOfType("incorrectly_opened_comment")[0];
    assert.equal(reason?.parent?.type, outcome, input);
  }
});

test("a missing DOCTYPE is repairable while the first token can still be preamble content", () => {
  const parser = createParser();
  for (const [prefix, completion] of [
    ["<", "!--x-->"],
    ["</", "!>"],
    ["&", "Tab;"],
    ["&NewL", "ine;"],
    ["&#01", "3;"],
    ["&#x02", "0;"],
  ]) {
    for (const [suffix, outcome] of [
      ["", "incomplete_syntax"],
      [`${completion}<!doctype html>`, undefined],
    ]) {
      const source = prefix + suffix;
      const root = parser.parse(source).rootNode;
      const reason =
        root.childForFieldName("issue")?.firstNamedChild?.firstNamedChild;
      assert.equal(reason?.type, outcome && "missing_doctype", source);
      assert.equal(reason?.parent?.type, outcome, source);
    }
  }
  for (const source of ["<p", "&TAX", "&#2", "&#x3", "&#x02;"]) {
    const issue = parser.parse(source).rootNode.childForFieldName("issue");
    assert.equal(issue?.firstNamedChild?.type, "invalid_syntax", source);
  }
});

test("unquoted source after a public identifier is a system identifier, and after a system identifier is extra content", () => {
  const parser = createParser();
  for (const [declaration, reason, text] of [
    ['<!doctype html PUBLIC "x" y>', "unquoted_doctype_identifier", "y"],
    ['<!doctype html PUBLIC "x"y z>', "unquoted_doctype_identifier", "y z"],
    [
      '<!doctype html PUBLIC "x" SYSTEM "y">',
      "unquoted_doctype_identifier",
      'SYSTEM "y"',
    ],
    ["<!doctype html SYSTEM y>", "unquoted_doctype_identifier", "y"],
    ['<!doctype html PUBLIC "x" "y" z>', "unexpected_doctype_content", "z"],
    ['<!doctype html SYSTEM "y"z>', "unexpected_doctype_content", "z"],
  ]) {
    const root = parser.parse(declaration).rootNode;
    assert.ok(!root.hasError, declaration);
    assert.deepEqual(
      ["unquoted_doctype_identifier", "unexpected_doctype_content"]
        .flatMap((type) => root.descendantsOfType(type))
        .map((node) => [node.type, node.text, node.parent?.type]),
      [[reason, text, "invalid_syntax"]],
      declaration,
    );
  }
});

test("only image names reprocessed by the HTML body rules receive the spelling diagnostic", () => {
  for (const { source, spellings } of [
    { source: "<img><image-x></image-x></image>", spellings: [] },
    {
      source: "<svg><image/><foreignObject><IMAGE src=x></foreignObject></svg>",
      spellings: ["IMAGE"],
    },
    {
      source: "<math><image/><mtext><ImAgE/></mtext></math>",
      spellings: ["ImAgE"],
    },
    { source: "<table><image></table>", spellings: ["image"] },
    { source: "<frameset><image/></frameset><image/>", spellings: [] },
    { source: '<image src=">"', spellings: [] },
    { source: '<image src=">">', spellings: ["image"] },
  ]) {
    const root = createParser().parse(source).rootNode;
    assert.ok(!root.hasError, source);
    const reasons = root.descendantsOfType("unexpected_image_start_tag");
    assert.deepEqual(
      reasons.map((node) => node.text),
      spellings,
      source,
    );
    for (const reason of reasons) {
      const issue = reason.parent?.parent;
      const name = issue?.parent;
      const from = source.indexOf(`<${reason.text}`) + 1;
      assert.equal(name?.parent?.childForFieldName("name")?.id, name?.id);
      assert.equal(name?.childForFieldName("issue")?.id, issue?.id);
      for (const node of [
        name,
        issue,
        reason.parent,
        reason,
        reason.firstNamedChild,
      ]) {
        assert.deepEqual(
          [node?.startIndex, node?.endIndex],
          [from, from + 5],
          source,
        );
      }
    }
  }
});

test("names with long common prefixes compare in full", () => {
  const commonPrefixLength = 2048;
  const prefix = "a".repeat(commonPrefixLength);
  const tag = `x-long-${prefix}`;
  const doc = createParser().parse(
    `<${tag} ${prefix}x ${prefix}y ${prefix}x></${tag}>`,
  ).rootNode;
  assert.ok(!doc.hasError);
  assert.deepEqual(
    doc.descendantsOfType("duplicate_attribute").map((n) => n.text),
    [`${prefix}x`],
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

test("a duplicate attribute name at EOF can still become distinct on either tag", () => {
  const parser = createParser();
  for (const tag of ["<p", "<p></p"]) {
    for (const last of ["ID", "a\u0000b"]) {
      for (const [suffix, expected] of [
        ["", "incomplete_syntax"],
        [" ", "invalid_syntax"],
        ["='", "invalid_syntax"],
        ["x>", undefined],
      ]) {
        const source = `${tag} ${last.toLowerCase()} ${last}${suffix}`;
        const root = parser.parse(source).rootNode;
        assert.ok(!root.hasError, source);
        const duplicate = root.descendantsOfType("duplicate_attribute")[0];
        assert.equal(duplicate?.parent?.type, expected, source);
        if (duplicate) assert.equal(duplicate.text, last, source);
      }
    }
  }
});

test("a solidus after any unquoted value part stays in the value", () => {
  const parser = createParser();
  for (const part of ["<", '"', "=", "`", "&amp;", "&", "\u0000"]) {
    for (const tag of ["<svg", "<p></p"]) {
      const value = `v${part}/c`;
      const source = `<!doctype html>${tag} a=${value} a>x</svg>`;
      const root = parser.parse(source).rootNode;
      assert.ok(!root.hasError, source);
      assert.deepEqual(
        root.descendantsOfType("attribute_value").map((node) => node.text),
        [value],
        source,
      );
      assert.deepEqual(
        root
          .descendantsOfType("duplicate_attribute")
          .map((node) => [node.text, node.startIndex]),
        [["a", source.indexOf(" a>") + 1]],
        source,
      );
      assert.equal(root.descendantsOfType("solidus").length, 0, source);
    }
    const source = `<!doctype html><svg a=v${part}/>x</svg>`;
    const svg = parser.parse(source).rootNode.descendantsOfType("element")[0];
    assert.equal(svg.childForFieldName("end_tag")?.text, "</svg>", source);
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

test("only the nearest table supplies matching cell and group end tags", () => {
  for (const [outer, inner] of [
    ["thead", "tbody"],
    ["tbody", "tfoot"],
    ["tfoot", "thead"],
  ]) {
    for (const [cell, nested] of [
      ["td", "th"],
      ["th", "td"],
    ]) {
      const stray = [`</${cell}>`, `</${outer}>`];
      const outerStart = `<table><${outer}><tr><${cell}>`;
      const innerTable = `<table><${inner}><tr><${nested}>A${stray.join("")}B</table>`;
      const root = createParser().parse(
        `<!doctype html>${outerStart}${innerTable}C</table>`,
      ).rootNode;
      assert.ok(!root.hasError);
      assert.deepEqual(
        root.descendantsOfType("unexpected_end_tag").map((tag) => tag.text),
        stray,
      );
      const tables = root
        .descendantsOfType("element")
        .filter((node) => node.namedChild(0)?.text === "<table>");
      assert.equal(tables[1]?.text, innerTable);
      assert.equal(tables[0]?.text, `${outerStart}${innerTable}C</table>`);
    }
  }
});

test("a column group ends before any end tag except its own, col or template", () => {
  for (const [name, closes] of [
    ["x-a", true],
    ["g", true],
    ["mglyph", true],
    ["div", true],
    ["col", false],
    ["template", false],
  ]) {
    const source = `<!doctype html><table><colgroup></${name}><col></table>`;
    const root = createParser().parse(source).rootNode;
    assert.ok(!root.hasError, source);
    const colgroup = root
      .descendantsOfType("element")
      .find((n) => n.childForFieldName("start_tag")?.text === "<colgroup>");
    assert.equal(
      colgroup?.text,
      closes ? "<colgroup>" : `<colgroup></${name}><col>`,
      source,
    );
    assert.deepEqual(
      root.descendantsOfType("implied_colgroup").map((n) => n.text),
      closes ? ["<col>"] : [],
      source,
    );
    assert.deepEqual(
      root.descendantsOfType("unexpected_end_tag").map((n) => n.text),
      [`</${name}>`],
      source,
    );
  }
});

test("a template or cell hides outer names until its own end tag", () => {
  for (const name of ["div", "span", "x-a"]) {
    for (const [begin, end] of [
      ["<template>", "</template>"],
      ["<table><tr><td>", "</td></tr></table>"],
      ["<table><tr><th>", "</th></tr></table>"],
    ]) {
      const start = `<${name}>`;
      const close = `</${name}>`;
      const source = `${start}${begin}${start}i${close}<em>${close}x</em>${end}${close}`;
      const root = createParser().parse(source).rootNode;
      assert.ok(!root.hasError, source);
      const owners = root
        .descendantsOfType("element")
        .filter((n) => n.childForFieldName("start_tag")?.text === start);
      assert.deepEqual(
        owners.map((n) => n.childForFieldName("end_tag")?.startIndex),
        [source.lastIndexOf(close), source.indexOf(close)],
        source,
      );
      assert.deepEqual(
        root
          .descendantsOfType("unexpected_end_tag")
          .map((n) => [n.text, n.startIndex]),
        [[close, source.indexOf("<em>") + 4]],
        source,
      );
    }
  }
});

test("a template keeps its insertion mode after a child or nested template closes", () => {
  const parser = createParser();
  const nested = "<template><col></template>";
  for (const [first, next, parent] of [
    ["text<meta>", "tr", "element"],
    ["<span></span>", "tr", "unexpected_start_tag"],
    ["<col>", "div", "unexpected_start_tag"],
    ["<tbody></tbody>", "tr", "implied_tbody"],
    ["<tbody></tbody>", "col", "implied_colgroup"],
    ["<tr></tr>", "th", "implied_tr"],
    ["<td></td>", "th", "element"],
    ["<td></td>", "tr", "unexpected_start_tag"],
    ["<tr></tr><div>", "caption", "unexpected_start_tag"],
  ]) {
    for (const between of ["", nested]) {
      const prefix = `<template>${first}${between}`;
      const tag = `<${next}>`;
      const source = `${prefix}${tag}</template>`;
      const root = parser.parse(source).rootNode;
      assert.ok(!root.hasError, source);
      const start = root
        .descendantsOfType("start_tag")
        .find((n) => n.startIndex === prefix.length);
      const owner = start?.parent;
      assert.equal(
        owner?.type === "element" ? owner.parent?.type : owner?.type,
        parent,
        source,
      );
    }
  }
});

test("the template insertion mode determines which direct characters and references are misplaced", () => {
  const parser = createParser();
  const content = " \tx &#32;&Tab;&amp;&<!--ok-->";
  const all = [" \tx ", "&#32;", "&Tab;", "&amp;", "&"];
  for (const [first, expected] of Object.entries({
    "": [],
    "<div></div>": [],
    "<col>": ["x", "&amp;", "&"],
    "<caption></caption>": all,
    "<tr></tr>": all,
    "<td></td>": all,
  })) {
    const input = `<template>${first}<template>nested</template>${content}</template>outside`;
    const root = parser.parse(input).rootNode;
    assert.ok(!root.hasError, input);
    const template = root.descendantsOfType("element")[0];
    const reasons = root.descendantsOfType("misplaced_table_text");
    assert.deepEqual(
      reasons.map((n) => n.text),
      expected,
      input,
    );
    for (const reason of reasons) {
      const issue = reason.parent?.parent;
      assert.equal(reason.parent?.type, "invalid_syntax", input);
      assert.equal(issue?.parent?.id, template.id, input);
      assert.equal(
        input.slice(issue.startIndex, issue.endIndex),
        reason.text,
        input,
      );
    }
  }
});

test("pending table characters share a placement decision until the next markup token", () => {
  const parser = createParser();
  for (const [before, after] of [
    ["<template><caption></caption>", "</template>"],
    ["<template><tr></tr>", "</template>"],
    ["<template><td></td>", "</template>"],
    ["<table>", "</table>"],
    ["<table><thead>", "</thead></table>"],
    ["<table><tbody>", "</tbody></table>"],
    ["<table><tfoot>", "</tfoot></table>"],
    ["<table><tr>", "</tr></table>"],
  ]) {
    for (const { text, expected } of [
      { text: " \t&#32;&NewLine;\0 &Tab;", expected: [] },
      { text: " &Tab;\0x&#32; ", expected: [" ", "&Tab;", "x", "&#32;", " "] },
      { text: " &Tab;<!--c-->x<!--c--> ", expected: ["x"] },
      { text: " &#0; ", expected: [" ", "&#0;", " "] },
      { text: " </>x", expected: [" ", "x"] },
      { text: " <1", expected: [" ", "<", "1"] },
    ]) {
      const input = `${before}${text}${after}`;
      const root = parser.parse(input).rootNode;
      assert.ok(!root.hasError, input);
      const ownerTag = before.startsWith("<template>")
        ? "<template>"
        : before.slice(before.lastIndexOf("<"));
      const owner = root
        .descendantsOfType("element")
        .find((n) => n.childForFieldName("start_tag")?.text === ownerTag);
      assert.ok(owner, input);
      assert.deepEqual(
        owner.descendantsOfType("misplaced_table_text").map((n) => n.text),
        expected,
        input,
      );
      for (const nul of owner.descendantsOfType("unexpected_null_character")) {
        assert.equal(nul.parent?.parent?.parent?.id, owner.id, input);
      }
      assert.equal(
        owner.descendantsOfType("unexpected_null_character").length,
        Number(text.includes("\0")),
        input,
      );
    }
  }
});

test("misplaced text keeps the input issue of each character the table or frameset rules ignore", () => {
  const parser = createParser();
  const problems = {
    "\u0000": "unexpected_null_character",
    "\u0001": "control_character_in_input_stream",
    "﷐": "noncharacter_in_input_stream",
  };
  for (const [before, character, owner] of [
    ["<table>", "\u0001", "misplaced_table_text"],
    ["<table>", "﷐", "misplaced_table_text"],
    ["<table>", "\u0000", "element"],
    ["<table><colgroup>", "\u0001", "misplaced_table_text"],
    ["<table><colgroup>", "\u0000", "element"],
    ["<template><col>", "\u0000", "misplaced_table_text"],
    ["<template><tr>", "\u0001", "misplaced_table_text"],
    ["<frameset>", "\u0000", "misplaced_frameset_text"],
    ["<frameset>", "﷐", "misplaced_frameset_text"],
  ]) {
    const source = `${before}x${character}y`;
    const root = parser.parse(source).rootNode;
    assert.ok(!root.hasError, source);
    const problem = root.descendantsOfType(problems[character])[0];
    assert.equal(problem?.parent?.type, "invalid_syntax", source);
    assert.equal(problem.text, character, source);
    const parent = problem.parent.parent?.parent;
    assert.equal(parent?.type, owner, source);
    if (owner !== "element")
      assert.equal(parent.parent?.type, "invalid_syntax", source);
  }
});

test("template table modes distinguish misplaced elements, ignored starts and permitted children", () => {
  const parser = createParser();
  for (const [children, expected] of Object.entries({
    "<caption></caption><meta><form><style>x</style>": ["<meta>", "<form>"],
    "<tr></tr><div>a</div><tr><td>b</td></tr>": ["<div>a</div>"],
    "<td></td><input type=hidden><th>x</th>": ["<input type=hidden>"],
    "<div></div><meta>": [],
    "<col><div><col>": [],
  })) {
    const root = parser.parse(`<template>${children}</template>`).rootNode;
    assert.ok(!root.hasError, children);
    const template = root.descendantsOfType("element")[0];
    const reasons = root.descendantsOfType("misplaced_table_element");
    assert.deepEqual(
      reasons.map((n) => n.text),
      expected,
      children,
    );
    for (const reason of reasons) {
      assert.equal(reason.parent?.parent?.parent?.id, template.id, children);
      assert.equal(reason.firstNamedChild?.type, "element", children);
    }
    assert.deepEqual(
      root.descendantsOfType("unexpected_start_tag").map((n) => n.text),
      children.startsWith("<col>") ? ["<div>"] : [],
      children,
    );
  }
});

test("a table end tag in template contents closes an open row, group or caption before it is ignored", () => {
  const parser = createParser();
  for (const [children, closed, next] of [
    ["<tr></table><td>x", "<tr>", ["implied_tr", "<td>x"]],
    ["<tbody><tr></table><tr>", "<tbody><tr>", ["implied_tbody", "<tr>"]],
    [
      "<caption><b></table><col>",
      "<caption><b>",
      ["implied_colgroup", "<col>"],
    ],
  ]) {
    const source = `<template>${children}</template>`;
    const root = parser.parse(source).rootNode;
    assert.ok(!root.hasError, source);
    const template = root.descendantsOfType("element")[0];
    assert.deepEqual(
      template.namedChildren.slice(1, -1).map((n) => [n.type, n.text]),
      [["element", closed], ["syntax_issue", "</table>"], next],
      source,
    );
  }
  for (const [children, owner] of [
    ["<tr><td></table>", "<td></table>"],
    ["<tr></tr><ul></table>", "<ul></table>"],
  ]) {
    const source = `<template>${children}</template>`;
    const root = parser.parse(source).rootNode;
    assert.ok(!root.hasError, source);
    assert.deepEqual(
      root
        .descendantsOfType("unexpected_end_tag")
        .map((n) => n.parent?.parent?.parent?.text),
      [owner],
      source,
    );
  }
});

test("only the initial DOCTYPE determines whether a table closes a paragraph through an open child", () => {
  const parser = createParser();
  const ibm = "http://www.ibm.com/data/dtd/v11/ibmxhtml1-transitional.dtd";
  for (const [preamble, quirks] of [
    ["<!--before--><!doctype HTML>", false],
    ["<!doctypehtml>", false],
    ["<!doctype svg><!doctype html>", true],
    ["<!doctype html><!doctype svg>", false],
    ['<!doctype html PUBLIC "HtMl">', true],
    ['<!doctype html PUBLIC "HTMLx">', false],
    ['<!doctype html PUBLIC "-//IETF//DTD HTML 2.0//EN">', true],
    ['<!doctype html PUBLIC "-//W3C//DTD HTML 4.01 Transitional//EN">', true],
    ['<!doctype html PUBLIC "-//W3C//DTD XHTML 1.0 Transitional//EN">', false],
    [`<!doctype html SYSTEM "${ibm.toUpperCase()}">`, true],
    [`<!doctype html SYSTEM "${ibm}x">`, false],
    ['<!doctype html SYSTEM "cut>', true],
    ['<!doctype html PUBLIC "id" junk>', true],
    ['<!doctype html SYSTEM "id" junk>', false],
  ]) {
    const source = `${preamble}<p><b>x<table></table>y</b></p>`;
    const root = parser.parse(source).rootNode;
    assert.ok(!root.hasError, source);
    const [paragraph, bold, table] = root.descendantsOfType("element");
    assert.equal(
      table.parent?.id,
      quirks ? bold.id : paragraph.parent?.id,
      source,
    );
    assert.equal(
      paragraph.childForFieldName("end_tag")?.text,
      quirks ? "</p>" : undefined,
      source,
    );
  }
});

test("start tags close the current element only within the relevant HTML scope", () => {
  for (const [outer, current, next, closes, missing] of [
    ["div", "p", "summary", true, true],
    ["ruby", "p", "rt", true, true],
    ["div", "p", "rt", false, false],
    ["div", "rt", "rp", false, false],
    ["div", "rp", "rt", false, false],
    ["ruby", "rt", "rp", true, false],
    ["ruby", "rp", "rt", true, false],
    ["ruby", "rtc", "rt", false, false],
    ["ruby", "rtc", "rb", true, true],
    ["select", "p", "option", true, true],
    ["select", "optgroup", "option", false, false],
    ["select", "optgroup", "optgroup", true, false],
    ["div", "optgroup", "optgroup", false, false],
    ["div", "option", "option", true, false],
    ["div", "option", "optgroup", true, false],
    ["div", "option", "hr", false, false],
    ["div", "optgroup", "hr", false, false],
    ["select", "option", "hr", true, false],
    ["select", "optgroup", "hr", true, false],
    ["div", "nobr", "nobr", true, true],
    ["a", "select", "a", false, false],
    ["button", "select", "button", false, false],
  ]) {
    const prefix = `<${outer}><${current}>x`;
    const source = `${prefix}<${next}>y`;
    const root = createParser().parse(source).rootNode;
    assert.ok(!root.hasError, source);
    const element = root
      .descendantsOfType("element")
      .find((n) => n.childForFieldName("start_tag")?.text === `<${current}>`);
    assert.ok(element, source);
    const following = root
      .descendantsOfType("element")
      .find((n) => n.startIndex === prefix.length);
    assert.equal(
      following?.parent?.id,
      closes ? element.parent?.id : element.id,
      source,
    );
    assert.equal(
      element.endIndex,
      closes ? prefix.length : source.length,
      source,
    );
    assert.equal(
      element
        .childrenForFieldName("issue")
        .some(
          (n) =>
            n.startIndex === prefix.length &&
            n.firstNamedChild?.firstNamedChild?.type === "missing_end_tag",
        ),
      missing,
      source,
    );
  }
});

test("select and ruby diagnose the inserted start name after implied ends", () => {
  const parser = createParser();
  const select = "misplaced_select_start_tag";
  const ruby = "misplaced_ruby_start_tag";
  for (const [prefix, name, reason] of [
    ["<select><option><div>", "OPTION", select],
    ["<select><option><x-child>", "OPTGROUP", select],
    ["<select><optgroup><span>", "HR", select],
    ["<select><optgroup><span>", "OPTGROUP", select],
    ["<select><optgroup><span>", "OPTION", ""],
    ["<select><option>A", "OPTION", ""],
    ["<select><optgroup><option>A", "HR", ""],
    ["<select><option><template>", "HR", ""],
    ["<option><span>", "OPTION", ""],
    ["<ruby><span>", "RB", ruby],
    ["<ruby><span>", "RTC", ruby],
    ["<ruby><span><p>", "RT", ruby],
    ["<ruby><span><x-child>", "RP", ruby],
    ["<ruby><rtc>", "RT", ""],
    ["<ruby><rtc>", "RTC", ""],
    ["<ruby><rt>x", "RP", ""],
    ["<ruby><span></span>", "RB", ""],
    ["<ruby><svg><desc><span>", "RT", ruby],
    ["<svg><g>", "RT", ""],
    ["<math><mi>", "RP", ruby],
    ["<span>", "RT", ruby],
    ["", "RB", ruby],
  ]) {
    const source = `${prefix}<${name} id=x>y`;
    const root = parser.parse(source).rootNode;
    assert.ok(!root.hasError, source);
    const start = root
      .descendantsOfType("start_tag")
      .find((n) => n.startIndex === prefix.length);
    assert.ok(start, source);
    const tagName = start.childForFieldName("name");
    assert.equal(tagName?.text, name, source);
    assert.equal(start.descendantsOfType("attribute")[0]?.text, "id=x", source);
    assert.equal(
      start.parent?.childForFieldName("start_tag")?.id,
      start.id,
      source,
    );
    const issue = tagName.childForFieldName("issue");
    assert.deepEqual(
      root.descendantsOfType([select, ruby]).map((n) => n.type),
      reason ? [reason] : [],
      source,
    );
    if (reason) {
      assert.equal(issue?.firstNamedChild?.type, "invalid_syntax", source);
      const detail = issue.firstNamedChild.firstNamedChild;
      assert.equal(detail?.type, reason, source);
      assert.equal(detail.firstNamedChild?.text, name, source);
      assert.equal(issue.startIndex, prefix.length + 1, source);
      assert.equal(issue.endIndex, prefix.length + 1 + name.length, source);
    } else assert.equal(issue, null, source);
  }
});

test("formatting markers and foreign anchors preserve the enclosing link", () => {
  for (const [open, close] of [
    ["<applet>", "</applet>"],
    ["<marquee>", "</marquee>"],
    ["<object>", "</object>"],
    ["<template>", "</template>"],
    ["<table><caption>", "</caption></table>"],
    ["<table><tr><td>", "</td></tr></table>"],
    ["<svg>", "</svg>"],
  ]) {
    const source = `<a>${open}<a>x</a>${close}</a>`;
    const root = createParser().parse(source).rootNode;
    const links = root
      .descendantsOfType("element")
      .filter((n) => n.childForFieldName("start_tag")?.text === "<a>");
    assert.deepEqual(
      links.map((n) => n.text),
      [source, "<a>x</a>"],
      source,
    );
    assert.equal(root.descendantsOfType("missing_end_tag").length, 0, source);
  }
});

test("a new HTML anchor removes an out-of-scope anchor after the last formatting marker", () => {
  for (const { inside, close, unexpected } of [
    { inside: "<select>", close: "</select>", unexpected: false },
    { inside: "<table>", close: "</table>", unexpected: false },
    {
      inside: "<svg><foreignObject>",
      close: "</a></foreignObject></svg>",
      unexpected: true,
    },
    { inside: "<span><select>", close: "</select></span>", unexpected: false },
  ]) {
    const prior = `<a>${inside}<a>x${close}`;
    const root = createParser().parse(`${prior}y</a>`).rootNode;
    assert.ok(!root.hasError, prior);
    const body = root
      .childForFieldName("document_element")
      ?.childForFieldName("body");
    assert.ok(body);
    const outer = body.firstNamedChild;
    assert.ok(outer);
    assert.equal(outer.text, prior);
    assert.equal(outer.childForFieldName("end_tag"), null);
    assert.equal(outer.nextNamedSibling?.text, "y");
    assert.equal(
      outer.descendantsOfType("missing_end_tag").at(-1)?.startIndex,
      prior.length,
    );
    assert.deepEqual(
      body.descendantsOfType("unexpected_end_tag").map((n) => n.text),
      unexpected ? ["</a>"] : [],
    );
  }
});

test("a replacement frameset closes open elements at the end of the implied body", () => {
  for (const { prefix, missing } of [
    { prefix: "<div><p>", missing: ["<div>"] },
    { prefix: "<x-a><p>", missing: ["<p>", "<x-a>"] },
    { prefix: "<svg><foreignObject>", missing: ["<foreignObject>", "<svg>"] },
    { prefix: "<math><mi>", missing: ["<mi>", "<math>"] },
  ]) {
    const source = `${prefix}<frameset></frameset>`;
    const root = createParser().parse(source).rootNode;
    assert.ok(!root.hasError, source);
    const body = root
      .childForFieldName("document_element")
      ?.childForFieldName("body");
    assert.equal(body?.text, "<frameset></frameset>", source);
    const prior = body.previousNamedSibling;
    assert.equal(prior?.type, "implied_body", source);
    assert.equal(prior.endIndex, prefix.length, source);
    assert.deepEqual(
      prior
        .descendantsOfType("missing_end_tag")
        .map((n) => [
          n.parent?.parent?.parent?.childForFieldName("start_tag")?.text,
          n.startIndex,
          n.endIndex,
        ]),
      missing.map((tag) => [tag, prefix.length, prefix.length]),
      source,
    );
  }
});

test("foreign and nested framesets keep their own positions around a document frameset", () => {
  const pair = "<frameset></frameset>";
  const svg = `<svg><g>${pair}</g></svg>`;
  const frameset = `<frameset>${pair}</frameset>`;
  const root = createParser().parse(svg + frameset).rootNode;
  assert.ok(!root.hasError);
  const body = root
    .childForFieldName("document_element")
    ?.childForFieldName("body");
  assert.equal(body?.text, frameset);
  assert.equal(body.previousNamedSibling?.text, svg);
  assert.deepEqual(
    root
      .descendantsOfType("element")
      .filter((n) => n.childForFieldName("start_tag")?.text === "<frameset>")
      .map((n) => [
        n.startIndex,
        n.parent?.type,
        n.parent?.childForFieldName("start_tag")?.text,
      ]),
    [
      [svg.indexOf(pair), "element", "<g>"],
      [svg.length, "implied_html", undefined],
      [svg.length + "<frameset>".length, "element", "<frameset>"],
    ],
  );
});

test("a trailing reference after a frameset is repairable while it can become whitespace", () => {
  const parser = createParser();
  const before = "<frameset></frameset>x<div>";
  for (const [spelling, outcome] of [
    ["&Ta", "incomplete_syntax"],
    ["&Tab;", undefined],
    ["&amp;", "invalid_syntax"],
    ["&#3", "incomplete_syntax"],
    ["&#3;", "invalid_syntax"],
    ["&#32;", undefined],
    ["&#x2", "incomplete_syntax"],
    ["&#x20;", undefined],
    ["&#x3", "invalid_syntax"],
  ]) {
    const root = parser.parse(before + spelling).rootNode;
    assert.ok(!root.hasError, spelling);
    assert.deepEqual(
      root
        .descendantsOfType("content_after_body")
        .filter((node) => node.startIndex >= before.length)
        .map((node) => [node.text, node.parent?.type]),
      outcome ? [[spelling, outcome]] : [],
      spelling,
    );
  }
});

test("foreign characters have the same effect on frameset replacement inside and outside CDATA", () => {
  const parser = createParser();
  for (const [text, body] of [
    ["\u0000", "element"],
    [" \t", "element"],
    [" \u0001 ", "implied_body"],
    ["\uFFFF", "implied_body"],
    ["\uFFFD", "implied_body"],
  ]) {
    for (const content of [text, `<![CDATA[${text}]]>`]) {
      const source = `<svg>${content}</svg><frameset></frameset>`;
      const root = parser.parse(source).rootNode;
      assert.ok(!root.hasError, source);
      assert.equal(
        root.childForFieldName("document_element")?.childForFieldName("body")
          ?.type,
        body,
        source,
      );
    }
  }
});

test("a br end tag reprocessed by the body rules from foreign content disallows a later frameset", () => {
  const parser = createParser();
  for (const [content, body] of [
    ["<svg></br></svg>", "implied_body"],
    ["<math><mi></br></mi></math>", "implied_body"],
    ["<math><mi><svg></br></svg></mi></math>", "implied_body"],
    ["<svg><desc></br></desc></svg>", "implied_body"],
    [
      '<math><annotation-xml encoding="text/html"></br></annotation-xml></math>',
      "implied_body",
    ],
    ["<math><mi></p></mi></math>", "element"],
  ]) {
    const source = `<div>${content}</div><frameset></frameset>`;
    const root = parser.parse(source).rootNode;
    assert.ok(!root.hasError, source);
    assert.equal(
      root.childForFieldName("document_element")?.childForFieldName("body")
        ?.type,
      body,
      source,
    );
  }
});

test("after the body end tag, a br end tag and characters other than whitespace, U+0000 and decode failures disallow a later frameset", () => {
  const parser = createParser();
  for (const [text, allowed] of [
    ["</br>", false],
    ["a", false],
    ["&amp;", false],
    ["&", false],
    ["< ", false],
    ["\u0001", false],
    ["&#32;", true],
    ["\0", true],
    ["\uD800", true],
  ]) {
    for (const source of [
      `<!doctype html><div></body>${text}</div><frameset>x`,
      `<!doctype html></body>${text}<frameset>x`,
      `<!doctype html></body></html>${text}<frameset>x`,
    ]) {
      const root = parser.parse(source).rootNode;
      assert.ok(!root.hasError, source);
      assert.deepEqual(
        root.descendantsOfType("unexpected_start_tag").map((n) => n.text),
        allowed ? [] : ["<frameset>"],
        source,
      );
    }
  }
});

test("the end tag selects normal, list item, button or special-element scope", () => {
  for (const [name, barrier, blocked] of [
    ["li", "ol", true],
    ["li", "section", false],
    ["p", "button", true],
    ["div", "button", false],
    ["dt", "section", false],
    ["span", "section", true],
    ["dialog", "section", false],
    ["x-a", "dialog", false],
    ["div", "select", true],
  ]) {
    const close = `</${name}>`;
    const source = `<${name}><${barrier}>${close}</${barrier}>${close}`;
    const root = createParser().parse(source).rootNode;
    assert.ok(!root.hasError, source);
    const owner = root.descendantsOfType("element")[0];
    assert.equal(
      owner.childForFieldName("end_tag")?.startIndex,
      blocked ? source.lastIndexOf(close) : source.indexOf(close),
      source,
    );
  }
});

test("a misnested formatting end keeps its block open until the written block end, also below a foreign namesake", () => {
  for (const [format, block] of [
    ["b", "div"],
    ["font", "section"],
    ["a", "p"],
  ]) {
    const before = `<${format}><${block}>x`;
    const close = `</${format}>`;
    const blockEnd = `</${block}>`;
    const source = `${before}${close}y${blockEnd}z${close}`;
    const root = createParser().parse(source).rootNode;
    assert.ok(!root.hasError, source);
    const [outer, inner] = root.descendantsOfType("element");
    assert.equal(inner.childForFieldName("end_tag")?.text, blockEnd, source);
    assert.deepEqual(
      inner.descendantsOfType("text").map((n) => n.text),
      ["x", "y"],
      source,
    );
    assert.equal(outer.endIndex, source.indexOf("z"), source);
    assert.equal(outer.nextNamedSibling?.text, "z", source);
    assert.deepEqual(
      inner.descendantsOfType("misnested_end_tag").map((n) => n.startIndex),
      [before.length],
      source,
    );
    assert.deepEqual(
      root.descendantsOfType("unexpected_end_tag").map((n) => n.startIndex),
      [source.lastIndexOf(close)],
      source,
    );
    assert.equal(root.descendantsOfType("missing_end_tag").length, 0, source);
  }
  for (const [format, block] of [
    ["a", "p"],
    ["font", "section"],
  ]) {
    const close = `</${format}>`;
    const source = `<svg><${format}><desc><${format}><${block}><x-a>x${close}y</${block}>`;
    const root = createParser().parse(source).rootNode;
    assert.ok(!root.hasError, source);
    assert.deepEqual(
      root.descendantsOfType("misnested_end_tag").map((n) => n.startIndex),
      [source.indexOf(close)],
      source,
    );
    assert.equal(
      root.descendantsOfType("unexpected_end_tag").length,
      0,
      source,
    );
  }
});

test("successive formatting ends keep the surviving block and release detached ancestors", () => {
  for (const { source, crossed, stray, block } of [
    {
      source: "<b><i><li></i></b>x</li>y",
      crossed: [10, 14],
      stray: [],
      block: "<li>",
    },
    {
      source: "<b><b><b><div></b></b></b>x</div>y</b>",
      crossed: [14, 18, 22],
      stray: [34],
      block: "<div>",
    },
    {
      source: "<b><span><li></b>x</li>y</span>",
      crossed: [13],
      stray: [24],
      block: "<li>",
    },
    {
      source: "<p><b></p><b><h1></b>x</b></h1>y</b>",
      crossed: [17, 22],
      stray: [32],
      block: "<h1>",
    },
  ]) {
    const root = createParser().parse(source).rootNode;
    assert.ok(!root.hasError, source);
    assert.deepEqual(
      root.descendantsOfType("misnested_end_tag").map((n) => n.startIndex),
      crossed,
      source,
    );
    assert.deepEqual(
      root.descendantsOfType("unexpected_end_tag").map((n) => n.startIndex),
      stray,
      source,
    );
    const [x, y] = root.descendantsOfType("text");
    assert.equal(x.parent?.childForFieldName("start_tag")?.text, block, source);
    assert.equal(y.parent?.type, "implied_body", source);
  }
});

test("adoption removes inline entries beyond the third and leaves the copy created at the eighth block", () => {
  for (const gap of [2, 3, 4]) {
    const source = `<b><i><u></u>${"<span>".repeat(gap)}<div></b>x</div>y</i>`;
    const root = createParser().parse(source).rootNode;
    assert.ok(!root.hasError);
    assert.deepEqual(
      root.descendantsOfType("unexpected_end_tag").map((n) => n.startIndex),
      gap < 3 ? [] : [source.lastIndexOf("</i>")],
    );
  }
  for (const { blocks, crossed, stray } of [
    { blocks: 7, crossed: [0], stray: [1, 2] },
    { blocks: 8, crossed: [0], stray: [2] },
    { blocks: 9, crossed: [0, 1], stray: [2] },
    { blocks: 16, crossed: [0, 1], stray: [] },
  ]) {
    const prefix = `<b>${"<div>".repeat(blocks)}`;
    const root = createParser().parse(`${prefix}</b>x</b>x</b>`).rootNode;
    assert.ok(!root.hasError);
    assert.deepEqual(
      root.descendantsOfType("misnested_end_tag").map((n) => n.startIndex),
      crossed.map((i) => prefix.length + 5 * i),
    );
    assert.deepEqual(
      root.descendantsOfType("unexpected_end_tag").map((n) => n.startIndex),
      stray.map((i) => prefix.length + 5 * i),
    );
  }
  for (const blocks of [7, 8, 9]) {
    const prefix = `<b>${"<div>".repeat(blocks - 1)}<h1></b>`;
    const root = createParser().parse(`${prefix}<h2>x</h2>y</h1>`).rootNode;
    assert.ok(!root.hasError);
    const h2 = root
      .descendantsOfType("start_tag")
      .find((n) => n.text === "<h2>");
    assert.equal(
      h2?.parent?.parent?.childForFieldName("start_tag")?.text,
      blocks === 8 ? "<h1>" : "<div>",
    );
    assert.deepEqual(
      root.descendantsOfType("unexpected_end_tag").map((n) => n.text),
      blocks === 8 ? [] : ["</h1>"],
    );
  }
});

test("elements removed by an adoption whose end tag name reaches EOF stay repairable", () => {
  const parser = createParser();
  const missingEnds = (source) => {
    const root = parser.parse(source).rootNode;
    assert.ok(!root.hasError, source);
    return root
      .descendantsOfType("missing_end_tag")
      .map(
        (reason) =>
          `${reason.parent?.parent?.parent?.childForFieldName("start_tag")?.text} ${reason.parent?.type}`,
      );
  };
  for (const { source, cut, closed } of [
    {
      source: "<b><span><div></b",
      cut: ["<div> incomplete_syntax", "<span> incomplete_syntax"],
      closed: ["<div> incomplete_syntax", "<span> invalid_syntax"],
    },
    {
      source: "<b><i><u><s><em><div></b",
      cut: [
        "<div> incomplete_syntax",
        "<em> incomplete_syntax",
        "<s> incomplete_syntax",
        "<u> incomplete_syntax",
        "<i> incomplete_syntax",
      ],
      closed: [
        "<div> incomplete_syntax",
        "<em> incomplete_syntax",
        "<s> incomplete_syntax",
        "<u> incomplete_syntax",
        "<i> invalid_syntax",
      ],
    },
    {
      source: "<b><span><div></b>x<b><span><div></b",
      cut: [
        "<div> incomplete_syntax",
        "<span> incomplete_syntax",
        "<div> incomplete_syntax",
        "<span> invalid_syntax",
      ],
      closed: [
        "<div> incomplete_syntax",
        "<span> invalid_syntax",
        "<div> incomplete_syntax",
        "<span> invalid_syntax",
      ],
    },
  ]) {
    assert.deepEqual(missingEnds(source), cut, source);
    assert.deepEqual(missingEnds(`${source}>`), closed, `${source}>`);
  }
});

test("an evicted formatting element uses the special-element barrier for its end tag", () => {
  for (const { opening, middle, expected } of [
    { opening: "<b>", middle: "<div>", expected: "unexpected_end_tag" },
    { opening: "<b x>", middle: "<div>", expected: "misnested_end_tag" },
    { opening: "<b>", middle: "<span>", expected: "end_tag" },
  ]) {
    const prefix = `${opening}<b><b><b></b></b></b>${middle}`;
    const root = createParser().parse(`${prefix}</b>x`).rootNode;
    assert.ok(!root.hasError);
    const end = root
      .descendantsOfType("end_tag")
      .find((n) => n.startIndex === prefix.length);
    assert.ok(end);
    if (expected === "end_tag")
      assert.equal(end.parent?.childForFieldName("end_tag")?.id, end.id);
    else assert.equal(end.parent?.type, expected);
  }
});

test("popping an object and clearing the last cell marker have distinct formatting effects", () => {
  for (const { prefix, expected } of [
    {
      prefix: "<table><b><object><table><a>",
      expected: ["unexpected_end_tag", "unexpected_end_tag"],
    },
    {
      prefix: "<table><td><b><object></td>t",
      expected: ["end_tag", "unexpected_end_tag"],
    },
    {
      prefix: "<table><td><b><object></object></td>t",
      expected: ["unexpected_end_tag", "unexpected_end_tag"],
    },
  ]) {
    const root = createParser().parse(`${prefix}</b></b>`).rootNode;
    assert.ok(!root.hasError);
    assert.deepEqual(
      root
        .descendantsOfType("end_tag")
        .filter((n) => n.startIndex >= prefix.length)
        .map((n) =>
          n.parent?.type === "unexpected_end_tag" ? n.parent.type : n.type,
        ),
      expected,
      prefix,
    );
  }
});

test("MathML text integration uses the current node after formatting reconstruction", () => {
  for (const tag of ["mglyph", "malignmark"]) {
    for (const text of ["", "x", "&amp;"]) {
      const prefix = `<math><mi><select><b></select>${text}`;
      const root = createParser().parse(`${prefix}<${tag}/>`).rootNode;
      assert.ok(!root.hasError);
      assert.deepEqual(
        root
          .descendantsOfType("non_void_element_trailing_solidus")
          .map((n) => n.startIndex),
        text ? [prefix.length + tag.length + 1] : [],
      );
    }
  }
});

test("a misnested formatting end pops the reconstructed copies above its block", () => {
  const prefix = "<u><div><ul><b></ul><object></object></u>";
  for (const { tail, text, unexpected } of [
    { tail: "</b>x</b>", text: ["x"], unexpected: ["</b>", "</b>"] },
    { tail: "x</b>y", text: ["x", "y"], unexpected: [] },
  ]) {
    const source = prefix + tail;
    const root = createParser().parse(source).rootNode;
    assert.ok(!root.hasError, source);
    const div = root
      .descendantsOfType("element")
      .find((n) => n.childForFieldName("start_tag")?.text === "<div>");
    assert.deepEqual(
      div?.namedChildren.filter((n) => n.type === "text").map((n) => n.text),
      text,
      source,
    );
    assert.deepEqual(
      root.descendantsOfType("misnested_end_tag").map((n) => n.text),
      ["</u>"],
      source,
    );
    assert.deepEqual(
      root.descendantsOfType("unexpected_end_tag").map((n) => n.text),
      unexpected,
      source,
    );
  }
});

test("a table structure start pops the reconstructed copies above the table", () => {
  for (const [tail, unexpected] of [
    ["</b>", ["</b>"]],
    ["y</b>", []],
  ]) {
    const source = `<table><b><table>x<td></td>${tail}`;
    const root = createParser().parse(source).rootNode;
    assert.ok(!root.hasError, source);
    assert.deepEqual(
      root.descendantsOfType("unexpected_end_tag").map((n) => n.text),
      unexpected,
      source,
    );
  }
});

test("a reconstructed copy as the current node keeps a heading, option or ruby element open", () => {
  for (const [source, outer, inner] of [
    ["<h1><p><b></p>x<h2>y", "<h1>", "<h2>"],
    ["<option><i><s></i>x<option>y", "<option>", "<option>"],
    ["<select><option><i><s></i>x<option>y", "<option>", "<option>"],
    ["<ruby><rb><i><s></i>x<rt>y", "<rb>", "<rt>"],
  ]) {
    const root = createParser().parse(source).rootNode;
    assert.ok(!root.hasError, source);
    const last = root.descendantsOfType("element").at(-1);
    assert.equal(last?.childForFieldName("start_tag")?.text, inner, source);
    assert.equal(
      last?.parent?.childForFieldName("start_tag")?.text,
      outer,
      source,
    );
  }
});

test("an implicitly closed formatting element takes precedence over a still-open namesake", () => {
  for (const { source, tail, reconstructed } of [
    { source: "<b>1<p><b>2</p>3</b>4", tail: "4", reconstructed: true },
    { source: "<b><span><b>x</span></b>y", tail: "y", reconstructed: false },
  ]) {
    const root = createParser().parse(source).rootNode;
    assert.ok(!root.hasError, source);
    const outer = root.descendantsOfType("element")[0];
    assert.equal(outer.childForFieldName("end_tag"), null, source);
    assert.equal(outer.descendantsOfType("text").at(-1)?.text, tail, source);
    const end = root.descendantsOfType("end_tag").at(-1);
    assert.equal(end?.startIndex, source.lastIndexOf("</b>"), source);
    assert.equal(
      end?.parent?.type,
      reconstructed ? "element" : "unexpected_end_tag",
      source,
    );
    assert.equal(outer.endIndex, source.length, source);
  }
});

test("formatting reconstruction follows character tokens, element starts and marker boundaries, also in integration points", () => {
  for (const { between, unexpected } of [
    { between: "&amp;", unexpected: [] },
    { between: "&?", unexpected: [] },
    { between: "<!--x-->", unexpected: [0] },
    { between: "<span></span>", unexpected: [] },
    { between: "<div>x</div>", unexpected: [0] },
    { between: "<div>x</div>&amp;", unexpected: [] },
    { between: "<object></b></object>", unexpected: [1] },
    { between: "<template></b></template>", unexpected: [1, 0] },
    { between: "<x-name></x-name>", unexpected: [] },
  ]) {
    const source = `<p><b></p>${between}</b>`;
    const root = createParser().parse(source).rootNode;
    assert.ok(!root.hasError, source);
    const closes = [...source.matchAll(/<\/b>/g)].map((m) => m.index).reverse();
    assert.deepEqual(
      root.descendantsOfType("unexpected_end_tag").map((n) => n.startIndex),
      unexpected.map((i) => closes[i]),
      source,
    );
  }
  for (const context of ["<svg><desc>", "<math><mi>"]) {
    for (const [between, unexpected] of [
      ["x", []],
      ["&amp;", []],
      ["", ["</b>"]],
    ]) {
      const source = `${context}<p><b></p>${between}</b>`;
      const root = createParser().parse(source).rootNode;
      assert.ok(!root.hasError, source);
      assert.deepEqual(
        root.descendantsOfType("unexpected_end_tag").map((n) => n.text),
        unexpected,
        source,
      );
    }
  }
});

test("closing a reconstructed ancestor pops its reconstructed child until the next character", () => {
  for (const { between, expected } of [
    { between: "", expected: [19] },
    { between: "z", expected: [] },
  ]) {
    const source = `<p><i><b>x</p>y</i>${between}</b>`;
    const root = createParser().parse(source).rootNode;
    assert.ok(!root.hasError, source);
    assert.deepEqual(
      root.descendantsOfType("unexpected_end_tag").map((n) => n.startIndex),
      expected,
      source,
    );
  }
});

test("a crossed reconstructed end leaves older copies of the popped name on the stack", () => {
  for (const inner of ["b", "strong"]) {
    const prefix = `<p><${inner}><i><${inner}>x</p>y`;
    const close = `</${inner}>`;
    const root = createParser().parse(`${prefix}</i>${close}${close}`).rootNode;
    assert.ok(!root.hasError);
    assert.deepEqual(
      root.descendantsOfType("misnested_end_tag").map((n) => n.startIndex),
      [prefix.length],
    );
    assert.deepEqual(
      root.descendantsOfType("unexpected_end_tag").map((n) => n.startIndex),
      [prefix.length + 4],
    );
    assert.equal(
      root.descendantsOfType("end_tag").at(-1)?.parent?.type,
      "implied_body",
    );
  }
});

test("a displaced entry shadowed by a written namesake stays below younger copies", () => {
  const source = "<b><u></b><span><li><i></li><u></u></i></u>x";
  const root = createParser().parse(source).rootNode;
  assert.ok(!root.hasError);
  const span = root
    .descendantsOfType("element")
    .find((n) => n.childForFieldName("start_tag")?.text === "<span>");
  assert.equal(span?.endIndex, source.lastIndexOf("</u>"));
  assert.deepEqual(root.descendantsOfType("unexpected_end_tag"), []);
  assert.equal(
    root.descendantsOfType("text").at(-1)?.parent?.type,
    "implied_body",
  );
});

test("equivalent formatting entries compete across paragraph ends until a marker", () => {
  for (const { former, later, after } of [
    { former: "<b a=x>", later: "<b A='x'>", after: [12] },
    { former: "<b a=x>", later: "<b a=X>", after: [] },
    { former: "<b c='&amp;'>", later: "<b c=&#38;>", after: [12] },
  ]) {
    const prefix = `<p>${former}</p><p>${later.repeat(3)}</p>x`;
    const root = createParser().parse(prefix + "</b>".repeat(4)).rootNode;
    assert.ok(!root.hasError);
    assert.deepEqual(
      root
        .descendantsOfType("unexpected_end_tag")
        .map((n) => n.startIndex - prefix.length),
      after,
    );
  }
});

test("formatting ends inside a template and after a written namesake retain their owners", () => {
  const content = "<p><b a=x></p><p><b a=x><b a=x><b a=x></p>x</b></b></b></b>";
  for (const { before, after, position } of [
    { before: "<template>", after: "</template>", position: 65 },
    { before: "<b>", after: "</b>", position: 62 },
  ]) {
    const source = before + content + after;
    const root = createParser().parse(source).rootNode;
    assert.ok(!root.hasError, source);
    assert.deepEqual(
      root.descendantsOfType("unexpected_end_tag").map((n) => n.startIndex),
      [position],
      source,
    );
    if (before === "<b>") {
      const outer = root
        .descendantsOfType("element")
        .find((n) => n.startIndex === 0);
      assert.equal(
        outer?.childForFieldName("end_tag")?.startIndex,
        position - 4,
      );
    }
  }
});

test("an intervening block inherits the order and surviving count of displaced formatting entries", () => {
  for (const { source, expected } of [
    { source: "<p><b><i><b>x</p><div>y</i></b></b></div>", expected: 27 },
    {
      source:
        "<p><b a=x></p><p><b a=x><b a=x><b a=x></p><div>x</b></b></b></b></div>",
      expected: 60,
    },
  ]) {
    const root = createParser().parse(source).rootNode;
    assert.ok(!root.hasError, source);
    assert.deepEqual(
      root.descendantsOfType("unexpected_end_tag").map((n) => n.startIndex),
      [expected],
      source,
    );
  }
});

test("a block can close all reconstructed namesakes in reverse opening order", () => {
  const source = "<p><b><i><b></p><div>x</b></i></b></div>";
  const root = createParser().parse(source).rootNode;
  assert.ok(!root.hasError);
  assert.deepEqual(
    root.descendantsOfType(["misnested_end_tag", "unexpected_end_tag"]),
    [],
  );
  assert.deepEqual(
    root.descendantsOfType("end_tag").map((n) => n.text),
    ["</p>", "</b>", "</i>", "</b>", "</div>"],
  );
});

test("a block retains reconstructed namesakes across differently ordered groups of end tags", () => {
  const crossed = new Set();
  let seed = 7;
  const starts = Array.from({ length: 1400 }, (_, i) => {
    seed = (seed * 48271) % 2147483647;
    if (seed % 2) crossed.add(i);
    return `<b a=${i}><i a=${i}><b c=${i}>`;
  });
  assert.equal(crossed.size, 712);
  const ends = starts.map((_, i) =>
    crossed.has(i) ? "</i></b></b>" : "</b></i></b>",
  );
  const prefix = `<p>${starts.join("")}</p><div>y`;
  const parser = createParser();
  let source = `${prefix}${ends.join("")}</div>`;
  let tree = parser.parse(source);
  for (const edit of [false, true]) {
    if (edit) {
      const group = 1390;
      const startIndex = prefix.length + group * 12;
      const endIndex = startIndex + 12;
      const replacement = crossed.has(group) ? "</b></i></b>" : "</i></b></b>";
      if (!crossed.delete(group)) crossed.add(group);
      source =
        source.slice(0, startIndex) + replacement + source.slice(endIndex);
      tree.edit({
        startIndex,
        oldEndIndex: endIndex,
        newEndIndex: endIndex,
        startPosition: { row: 0, column: startIndex },
        oldEndPosition: { row: 0, column: endIndex },
        newEndPosition: { row: 0, column: endIndex },
      });
      tree = parser.parse(source, tree);
    }
    const ordered = [...crossed].sort((a, b) => a - b);
    const roots = edit
      ? [tree.rootNode, createParser().parse(source).rootNode]
      : [tree.rootNode];
    for (const root of roots) {
      assert.ok(!root.hasError);
      assert.deepEqual(
        root.descendantsOfType("unexpected_end_tag").map((n) => n.startIndex),
        ordered.map((i) => prefix.length + 12 * i + 4),
      );
      assert.deepEqual(
        root.descendantsOfType("misnested_end_tag").map((n) => n.startIndex),
        ordered.map((i) => prefix.length + 12 * i),
      );
    }
  }
});

test("an overflowing formatting order preserves certain issues and the ranges of undecided ends", () => {
  for (const size of [1400, 8300]) {
    let seed = 7;
    const groups = Array.from({ length: size }, () => {
      seed = (seed * 48271) % 2147483647;
      return seed % 2;
    });
    const starts = groups.map((order, i) =>
      order
        ? `<b a=${i}><i a=${i}><b c=${i}>`
        : `<i a=${i}><b a=${i}><b c=${i}>`,
    );
    const prefix = `<p>${starts.join("")}</p><div>y`;
    const ends = "</i></b></b>";
    const after = prefix.length + groups.length * ends.length;
    const next =
      "<p><b a=0><i a=0><b c=0><i a=1><b a=1><b c=1><b a=2><i a=2><b c=2></p><div>y";
    const tail = `</b></i><em>x</em>${next}`;
    const source = `${prefix}${ends.repeat(size)}${tail}${ends.repeat(3)}</div></div>`;
    const parser = createParser();
    const tree = parser.parse(source);
    const root = tree.rootNode;
    assert.ok(!root.hasError);
    const stray = new Set(
      root.descendantsOfType("unexpected_end_tag").map((n) => n.startIndex),
    );
    const crossed = new Set(
      root.descendantsOfType("misnested_end_tag").map((n) => n.startIndex),
    );
    const written = new Map(
      root
        .descendantsOfType("end_tag")
        .filter((n) => n.startIndex >= prefix.length)
        .map((n) => [n.startIndex, n.endIndex]),
    );
    for (const [i, order] of groups.reverse().entries()) {
      const at = prefix.length + i * ends.length;
      if (!crossed.delete(at)) {
        const node = root.descendantForIndex(at, at + 4);
        const trace = [];
        const replay = createParser();
        replay.setLogger((name, params) => {
          if (
            name.startsWith("format_") &&
            trace.length < 20
          )
            trace.push([name, params]);
        });
        replay.parse(source);
        assert.fail(
          `missing misnested </i> at group ${i} of ${size}, index ${at}: ` +
            `found ${node.type} [${node.startIndex}, ${node.endIndex}) under ${node.parent?.type}; replay ${JSON.stringify(trace)}`,
        );
      }
      assert.ok(
        stray.delete(at + 4),
        `missing unexpected first </b> at group ${i}`,
      );
      const diagnosed = stray.delete(at + 8);
      if (order || size === 1400)
        assert.equal(diagnosed, !order, `last </b> at group ${i}`);
      for (const pos of [at, at + 4, at + 8])
        assert.equal(written.get(pos), pos + 4);
    }
    const resumed = after + tail.length;
    assert.deepEqual(
      [...stray],
      [after, after + 4, resumed + 4, resumed + 16, resumed + 20, resumed + 28],
    );
    assert.deepEqual([...crossed], [resumed, resumed + 12, resumed + 24]);
    assert.equal(written.get(after + 13), after + 18);

    if (size === 8300) {
      const before = after - 8;
      const insert = "<template></u></template>z";
      const endIndex = before + insert.length;
      tree.edit({
        startIndex: before,
        oldEndIndex: before,
        newEndIndex: endIndex,
        startPosition: { row: 0, column: before },
        oldEndPosition: { row: 0, column: before },
        newEndPosition: { row: 0, column: endIndex },
      });
      const edited = source.slice(0, before) + insert + source.slice(before);
      const incremental = parser.parse(edited, tree).rootNode;
      const fresh = createParser().parse(edited).rootNode;
      for (const reason of ["unexpected_end_tag", "misnested_end_tag"]) {
        const positions = incremental
          .descendantsOfType(reason)
          .map((n) => n.startIndex);
        assert.deepEqual(
          positions,
          fresh.descendantsOfType(reason).map((n) => n.startIndex),
        );
        assert.ok(
          !positions.includes(endIndex) && !positions.includes(endIndex + 4),
        );
        if (reason === "unexpected_end_tag")
          assert.ok(positions.includes(before + "<template>".length));
      }
      assert.ok(!incremental.hasError && !fresh.hasError);
    }
  }
});

test("reconstructed ends retain their order across more than one scanner window", () => {
  const first = "<p><b><i><b>x</p>";
  const ignored = "</u>".repeat(65);
  const source = `${first}${ignored}y</i></b></b>`;
  const root = createParser().parse(source).rootNode;
  assert.ok(!root.hasError);
  assert.deepEqual(
    root.descendantsOfType("unexpected_end_tag").map((n) => n.startIndex),
    [
      ...Array.from({ length: 65 }, (_, i) => first.length + 4 * i),
      first.length + ignored.length + 5,
    ],
  );
  assert.equal(
    root.descendantsOfType("end_tag").at(-1)?.parent?.type,
    "implied_body",
  );
});

test("a reconstructed end unwinds written inline children, preserves blocks and respects scope", () => {
  for (const { middle, child, written, unexpected, misnested } of [
    {
      middle: "<span></b>y</span>",
      child: "<span>",
      written: "<span>",
      unexpected: ["</span>"],
      misnested: [],
    },
    {
      middle: "<div><span></b>y</span></div>",
      child: "<span>",
      written: "<span>",
      unexpected: ["</span>"],
      misnested: ["</b>"],
    },
    {
      middle: "<div><p><span></b>y</p></div>",
      child: "<span>",
      written: "<span>",
      unexpected: [],
      misnested: ["</b>"],
    },
    {
      middle: "<svg><g></b>y",
      child: "<svg>",
      written: "<svg><g>",
      unexpected: [],
      misnested: [],
    },
    {
      middle: "<select></b></select></b>",
      child: "<select>",
      written: "<select></b></select>",
      unexpected: ["</b>"],
      misnested: [],
    },
  ]) {
    const root = createParser().parse(`<p><b></p>x${middle}`).rootNode;
    assert.ok(!root.hasError, middle);
    const element = root
      .descendantsOfType("element")
      .find((n) => n.childForFieldName("start_tag")?.text === child);
    assert.equal(element?.text, written, middle);
    assert.deepEqual(
      root.descendantsOfType("unexpected_end_tag").map((n) => n.text),
      unexpected,
      middle,
    );
    assert.deepEqual(
      root.descendantsOfType("misnested_end_tag").map((n) => n.text),
      misnested,
      middle,
    );
  }
});

test("a reconstructed end pops a copy hidden by its written namesake, without a later end of that name", () => {
  const parser = createParser();
  for (const source of [
    "<p><u><i></p><i></u>",
    "<p><u><i></p><b><i></u>",
    "<p><u><b></p><i><b></u>x",
    "<p><u><i></p><i></u></i>",
  ]) {
    const root = parser.parse(source).rootNode;
    assert.ok(!root.hasError, source);
    assert.deepEqual(
      root.descendantsOfType("misnested_end_tag").map((n) => n.text),
      ["</u>"],
      source,
    );
  }
});

test("a new anchor or nobr closes the elements written above its reconstructed namesake in scope", () => {
  for (const { source, written, sibling } of [
    { source: "<p><a></p>x<span><a>y", written: "<span>", sibling: true },
    { source: "<p><nobr></p>x<span><nobr>y", written: "<span>", sibling: true },
    {
      source: "<p><a></p>x<object><span><a>y",
      written: "<span><a>y",
      sibling: false,
    },
    {
      source: "<p><a></p>x<svg><foreignObject><span><a>y",
      written: "<span><a>y",
      sibling: false,
    },
  ]) {
    const root = createParser().parse(source).rootNode;
    assert.ok(!root.hasError, source);
    const elements = root.descendantsOfType("element");
    const span = elements.find(
      (n) => n.childForFieldName("start_tag")?.text === "<span>",
    );
    assert.equal(span?.text, written, source);
    assert.equal(elements.at(-1)?.parent?.type === "implied_body", sibling);
  }
});

test("a new nobr runs the adoption agency algorithm on a younger copy of its name", () => {
  const source = "<nobr><select><nobr><input type=hidden><nobr>x";
  const root = createParser().parse(source).rootNode;
  assert.ok(!root.hasError);
  const nobrs = root
    .descendantsOfType("element")
    .filter((n) => n.childForFieldName("start_tag")?.text === "<nobr>");
  assert.deepEqual(
    nobrs.map((n) => [n.startIndex, n.endIndex]),
    [
      [0, source.length],
      [14, 20],
      [39, source.length],
    ],
  );
  assert.equal(nobrs[2]?.parent?.startIndex, 0);
});

test("only the three youngest formatting entries with equivalent attributes are reconstructed", () => {
  for (const { starts, unexpected } of [
    {
      starts: ["<b class=x>", "<b class=x>", "<b class=x>", "<b class=x>"],
      unexpected: 1,
    },
    {
      starts: ["<b class=x>", "<b class=y>", "<b class=z>", "<b class=w>"],
      unexpected: 0,
    },
    {
      starts: [
        "<b a='&amp;' b>",
        "<b B A='&#38;'>",
        "<b a='&#x26;' b a=x>",
        "<b b='' a='&AMP;'>",
      ],
      unexpected: 1,
    },
    { starts: ["<b a=x>", "<b A=X>", "<b a=x>", "<b a=x>"], unexpected: 0 },
  ]) {
    const prefix = `<p>${starts.join("")}</p>x`;
    const root = createParser().parse(prefix + "</b>".repeat(4)).rootNode;
    assert.ok(!root.hasError, prefix);
    assert.deepEqual(
      root.descendantsOfType("unexpected_end_tag").map((n) => n.startIndex),
      unexpected ? [prefix.length + 12] : [],
      prefix,
    );
    const ends = root
      .descendantsOfType("end_tag")
      .filter((n) => n.startIndex >= prefix.length);
    assert.equal(ends.length, 4, prefix);
    assert.ok(
      ends
        .slice(0, 4 - unexpected)
        .every((n) => n.parent?.type === "implied_body"),
      prefix,
    );
  }
});

test("a heading end closes the nearest heading even when an outer heading has the written name", () => {
  const source = "<h1><section><h3><b>x</H1 a />y</section></h5>z";
  const root = createParser().parse(source).rootNode;
  assert.ok(!root.hasError);
  const [outer, , inner, bold] = root.descendantsOfType("element");
  assert.equal(inner.childForFieldName("end_tag")?.text, "</H1 a />");
  assert.equal(outer.childForFieldName("end_tag")?.text, "</h5>");
  assert.equal(inner.nextNamedSibling?.text, "y");
  assert.equal(outer.nextNamedSibling?.text, "z");
  assert.equal(bold.endIndex, source.indexOf("</H1"));
  assert.deepEqual(
    root
      .descendantsOfType("invalid_syntax")
      .map((n) => [n.firstNamedChild?.type, n.text]),
    [
      ["missing_end_tag", ""],
      ["mismatched_end_tag_name", "H1"],
      ["end_tag_with_attributes", "a"],
      ["end_tag_with_trailing_solidus", "/"],
      ["mismatched_end_tag_name", "h5"],
    ],
  );
});

test("a heading end cannot close an HTML heading across a scope boundary", () => {
  const parser = createParser();
  for (const [before, after] of [
    ["<table><tr><td>", "</td></tr></table>"],
    ["<template>", "</template>"],
    ["<svg><desc><em>", "</em></desc></svg>"],
  ]) {
    const source = `<h1>${before}x</h2>y${after}</h1>`;
    const root = parser.parse(source).rootNode;
    assert.ok(!root.hasError, source);
    assert.equal(
      root.descendantsOfType("element")[0].childForFieldName("end_tag")?.text,
      "</h1>",
      source,
    );
    assert.deepEqual(
      root.descendantsOfType("unexpected_end_tag").map((n) => n.text),
      ["</h2>"],
      source,
    );
    assert.equal(
      root.descendantsOfType("mismatched_end_tag_name").length,
      0,
      source,
    );
  }
});

test("SVG and MathML scope boundaries hide HTML ancestors across an integration point", () => {
  for (const name of ["div", "span", "x-a"]) {
    const close = `</${name}>`;
    for (const [before, after] of [
      ["<svg><desc><em>", "</em></desc></svg>"],
      ["<svg><title><em>", "</em></title></svg>"],
      ["<svg><foreignObject><em>", "</em></foreignObject></svg>"],
      ["<math><mi><em>", "</em></mi></math>"],
      [
        '<math><annotation-xml encoding="text/html"><em>',
        "</em></annotation-xml></math>",
      ],
    ]) {
      const source = `<${name}>${before}${close}x${after}${close}`;
      const root = createParser().parse(source).rootNode;
      assert.ok(!root.hasError, source);
      const outer = root.descendantsOfType("element")[0];
      assert.equal(
        outer.childForFieldName("end_tag")?.startIndex,
        source.lastIndexOf(close),
        source,
      );
      assert.deepEqual(
        root.descendantsOfType("unexpected_end_tag").map((n) => n.startIndex),
        [source.indexOf(close)],
        source,
      );
    }
    const source = `<${name}><svg><g>${close}`;
    const root = createParser().parse(source).rootNode;
    assert.ok(!root.hasError, source);
    assert.equal(
      root.descendantsOfType("element")[0].childForFieldName("end_tag")
        ?.startIndex,
      source.indexOf(close),
      source,
    );
  }
});

test("table scope reaches the current cell, row and group through an SVG integration point", () => {
  for (const name of ["td", "tr", "tbody", "table"]) {
    const prefix = "<template><table><tbody><tr><td><svg><desc><span>";
    const source = `${prefix}</${name}>x</span></desc></svg></td></tr></tbody></table></template>`;
    const root = createParser().parse(source).rootNode;
    assert.ok(!root.hasError, source);
    const owner = root
      .descendantsOfType("element")
      .find((n) => n.childForFieldName("start_tag")?.text === `<${name}>`);
    assert.equal(
      owner?.childForFieldName("end_tag")?.startIndex,
      prefix.length,
      source,
    );
    assert.ok(
      root
        .descendantsOfType("unexpected_end_tag")
        .every((n) => n.startIndex > prefix.length),
      source,
    );
  }
});

test("table start tags close an integration point and its foreign ancestors in table insertion modes", () => {
  const label = (node) =>
    node?.type === "element"
      ? node.childForFieldName("start_tag")?.text
      : node?.type;
  for (const [table, owner] of [
    ["<table>", "implied_tr"],
    ["<table><tr>", "<tr>"],
    ["<table><tr><td>", "<tr>"],
    ["<table><caption>", "implied_tr"],
  ]) {
    for (const foreign of [
      "<svg><desc>",
      "<svg><g><foreignObject><div>",
      "<math><mi>",
      '<math><annotation-xml encoding="text/html">',
    ]) {
      const prefix = table + foreign;
      const source = `${prefix}<td>x</table>`;
      const root = createParser().parse(source).rootNode;
      assert.ok(!root.hasError, source);
      const elements = root.descendantsOfType("element");
      const cell = elements.find((n) => n.startIndex === prefix.length);
      assert.equal(label(cell?.parent), owner, source);
      assert.equal(
        elements.find((n) => n.startIndex === table.length)?.endIndex,
        prefix.length,
        source,
      );
    }
  }
  for (const table of [
    "<table>",
    "<table><tbody>",
    "<table><tr>",
    "<table><tr><td>",
    "<table><caption>",
  ]) {
    for (const name of ["caption", "col", "tbody", "tr", "td"]) {
      const source = `${table}<svg><${name}>x</table>`;
      const root = createParser().parse(source).rootNode;
      assert.ok(!root.hasError, source);
      const child = root
        .descendantsOfType("element")
        .find((n) => n.startIndex === table.length + 5);
      assert.equal(label(child?.parent), "<svg>", source);
    }
  }
});

test("table insertion modes insert a form or hidden input without the body rules' implied ends or reconstruction", () => {
  for (const [source, keeps] of Object.entries({
    "<table><div><form>x</form></div></table>": false,
    "<table><svg><desc><form>x</form></desc></svg></table>": false,
    "<template><tr><div><form>x</form></div></tr></template>": false,
    "<table><div><p><form>x</form></p></div></table>": false,
    "<table><caption><div><form>x</form></div></table>": true,
    "<table><td><div><form>x</form></div></table>": true,
  })) {
    const root = createParser().parse(source).rootNode;
    assert.ok(!root.hasError, source);
    const form = root
      .descendantsOfType("element")
      .find((n) => n.childForFieldName("start_tag")?.text === "<form>");
    assert.equal(
      form?.endIndex,
      keeps
        ? source.indexOf("</form>") + "</form>".length
        : source.indexOf("<form>") + "<form>".length,
      source,
    );
    assert.ok(form?.parent?.childForFieldName("end_tag"), source);
    assert.deepEqual(
      root.descendantsOfType("unexpected_end_tag").map((n) => n.text),
      keeps ? [] : ["</form>"],
      source,
    );
  }
  for (const [source, owner] of [
    ["<table><select><input type=hidden>x</select></table>", "<select>"],
    ["<table><td><select><input type=hidden>x</select></table>", "<td>"],
  ]) {
    const root = createParser().parse(source).rootNode;
    assert.ok(!root.hasError, source);
    const input = root
      .descendantsOfType("element")
      .find(
        (n) => n.childForFieldName("start_tag")?.text === "<input type=hidden>",
      );
    assert.equal(
      input?.parent?.childForFieldName("start_tag")?.text,
      owner,
      source,
    );
  }
  for (const { source, reconstructed } of [
    {
      source: "<table><tr><x-a><b></x-a><input type=hidden></b>",
      reconstructed: false,
    },
    {
      source: "<table><x-a><span><b></span><input type=hidden></b>",
      reconstructed: false,
    },
    {
      source: "<template><tbody></tbody><x-a><b></x-a><input type=hidden></b>",
      reconstructed: false,
    },
    { source: "<table><tr><x-a><b></x-a><input></b>", reconstructed: true },
    {
      source: "<table><td><x-a><b></x-a><input type=hidden></b>",
      reconstructed: true,
    },
  ]) {
    const root = createParser().parse(source).rootNode;
    assert.ok(!root.hasError, source);
    assert.deepEqual(
      root.descendantsOfType("unexpected_end_tag").map((n) => n.text),
      reconstructed ? [] : ["</b>"],
      source,
    );
  }
});

test("foreign end tags cross detached forms and stop at live HTML elements", () => {
  for (const { source, end, owner, tail } of [
    {
      source:
        "<!doctype html><body><svg><foreignObject><form><svg></form></foreignObject>x",
      end: "</foreignObject>",
      owner: "<foreignObject>",
      tail: "<svg>",
    },
    {
      source: "<svg><foreignObject><form><math></form></svg>x",
      end: "</svg>",
      owner: "<svg>",
      tail: "implied_body",
    },
    {
      source: "<math><mi><form><svg></form></math>x",
      end: "</math>",
      owner: "<math>",
      tail: "implied_body",
    },
    {
      source: "<svg><foreignObject><form><math></svg>x",
      end: "</svg>",
      owner: null,
      tail: "<math>",
    },
    {
      source: "<svg><foreignObject><form><div><math></form></foreignObject>x",
      end: "</foreignObject>",
      owner: null,
      tail: "<math>",
    },
    {
      source:
        "<math><mi><form><svg></form><foreignObject><form><svg></form></math>x",
      end: "</math>",
      owner: "<math>",
      tail: "implied_body",
    },
    {
      source:
        "<svg><g><foreignObject><form><svg></form><foreignObject><form><math></form></g>x",
      end: "</g>",
      owner: "<g>",
      tail: "<svg>",
    },
    {
      source:
        "<svg><foreignObject><form><svg></form><foreignObject><form><math></form></svg></foreignObject>x",
      end: "</foreignObject>",
      owner: "<foreignObject>",
      tail: "<svg>",
    },
  ]) {
    const root = createParser().parse(source).rootNode;
    assert.ok(!root.hasError, source);
    const unexpected = root
      .descendantsOfType("unexpected_end_tag")
      .map((node) => node.text);
    assert.deepEqual(unexpected, owner ? [] : [end], source);
    const element = root
      .descendantsOfType("element")
      .find((node) => node.childForFieldName("end_tag")?.text === end);
    assert.equal(
      element?.childForFieldName("start_tag")?.startIndex,
      owner ? source.indexOf(owner) : undefined,
      source,
    );
    const parent = root.descendantsOfType("text").at(-1)?.parent;
    assert.equal(
      parent?.childForFieldName("start_tag")?.text ?? parent?.type,
      tail,
      source,
    );
  }
});

test("an end tag selects its HTML or foreign namesake in the active namespace", () => {
  const start = "<template><svg><template>";
  const end = "</template>";
  for (const [middle, tail, outerOwnsFirst] of [
    ["", `</svg>${end}`, false],
    ["<foreignObject><span>", "", true],
  ]) {
    const source = start + middle + end + tail;
    const root = createParser().parse(source).rootNode;
    assert.ok(!root.hasError, source);
    const templates = root
      .descendantsOfType("element")
      .filter((n) => n.childForFieldName("start_tag")?.text === "<template>");
    assert.deepEqual(
      templates.map((n) => n.childForFieldName("end_tag")?.startIndex),
      outerOwnsFirst
        ? [source.indexOf(end), undefined]
        : [source.lastIndexOf(end), source.indexOf(end)],
      source,
    );
    assert.equal(
      root.descendantsOfType("unexpected_end_tag").length,
      0,
      source,
    );
  }
});

test("document ends inside a descendant preserve its content and matching end tag", () => {
  for (const { source, child, misnested, trailing } of [
    {
      source: "<div></html>x</div>",
      child: "div",
      misnested: ["</html>"],
      trailing: ["x"],
    },
    {
      source: "<div></body><!--c--> &Tab;</html></div>",
      child: "div",
      misnested: ["</body>"],
      trailing: ["</"],
    },
    {
      source: "<p></body></html><span>x</span></p>",
      child: "p",
      misnested: [],
      trailing: ["<"],
    },
    {
      source: "<div></html>",
      child: "div",
      misnested: ["</html>"],
      trailing: [],
    },
  ]) {
    const root = createParser().parse(source).rootNode;
    assert.ok(!root.hasError, source);
    const element = root.descendantsOfType("element")[0];
    const end = source.endsWith(`</${child}>`) ? `</${child}>` : undefined;
    assert.equal(element.childForFieldName("end_tag")?.text, end, source);
    for (const [reason, expected] of Object.entries({
      misnested_end_tag: misnested,
      content_after_body: trailing,
      unexpected_end_tag: [],
    })) {
      assert.deepEqual(
        element.descendantsOfType(reason).map((n) => n.text),
        expected,
        source,
      );
    }
  }
});

test("content after the body resumes only on tokens that the after body rules reject", () => {
  for (const {
    source,
    html,
    trailing,
    misnested = [],
    stray = [],
    ignored = [],
  } of [
    { source: "</body>a</body>b", trailing: ["a", "b"] },
    { source: "</body></body>x", trailing: ["</body>", "x"] },
    {
      source: "</body>a</body></html>b",
      html: "</html>",
      trailing: ["a", "b"],
    },
    { source: "</body>a</body><div>b", trailing: ["a", "<"] },
    { source: "</html>a</html>b", html: "</html>", trailing: ["a", "b"] },
    { source: "</html></html>x", html: "</html>", trailing: ["</html>", "x"] },
    {
      source: "</body><div></body>x</div>",
      trailing: ["<div></body>x</div>", "x"],
      misnested: ["</body>"],
    },
    {
      source: "</html><object></body>x</object>y",
      html: "</html>",
      trailing: ["<object></body>x</object>"],
      stray: ["</body>"],
    },
    { source: "</body><html>x", trailing: ["x"], ignored: ["<html>"] },
    {
      source: "</html><html>x",
      html: "</html>",
      trailing: ["x"],
      ignored: ["<html>"],
    },
    { source: "</body></>x", trailing: ["x"] },
    { source: "</body><head>x", trailing: ["<head>"], ignored: ["<head>"] },
    { source: "</body></div>x", trailing: ["</div>"], stray: ["</div>"] },
    {
      source: "</html></br>x",
      html: "</html>",
      trailing: ["</br>"],
      stray: ["</br>"],
    },
    {
      source: "</body>a</body></div>",
      trailing: ["a", "</"],
      stray: ["</div>"],
    },
  ]) {
    const root = createParser().parse(`<!doctype html>${source}`).rootNode;
    assert.ok(!root.hasError, source);
    assert.equal(
      root.childForFieldName("document_element")?.childForFieldName("end_tag")
        ?.text,
      html,
      source,
    );
    for (const [reason, expected] of Object.entries({
      content_after_body: trailing,
      misnested_end_tag: misnested,
      unexpected_end_tag: stray,
      unexpected_start_tag: ignored,
    })) {
      assert.deepEqual(
        root.descendantsOfType(reason).map((n) => n.text),
        expected,
        `${source} ${reason}`,
      );
    }
  }
});

test("removing the form pointer's element preserves descendants and reconstructed copies and exposes the previous scope", () => {
  for (const { source, target, end, stray } of [
    {
      source: "<form><div></form>x</div>y",
      target: "div",
      end: "</div>",
      stray: [],
    },
    {
      source: "<span><form><i></form></span>",
      target: "span",
      end: "</span>",
      stray: [],
    },
    {
      source: "<x-a><form><i></form><form><u></form></x-a>",
      target: "x-a",
      end: "</x-a>",
      stray: [],
    },
    {
      source: "<span><form><div></form></span></div></span>",
      target: "span",
      end: "</span>",
      stray: ["</span>"],
    },
    {
      source: "<form><div></form><form>x</form></form></div>",
      target: "div",
      end: "</div>",
      stray: ["</form>"],
    },
    { source: "<form><p></form>x", target: "form", end: "</form>", stray: [] },
    {
      source: "<template><form><div></form>x</div></template>",
      target: "form",
      end: "</form>",
      stray: ["</div>"],
    },
  ]) {
    const root = createParser().parse(source).rootNode;
    assert.ok(!root.hasError, source);
    const element = root
      .descendantsOfType("element")
      .find((n) => n.childForFieldName("start_tag")?.text === `<${target}>`);
    assert.equal(
      element?.childForFieldName("end_tag")?.startIndex,
      source.lastIndexOf(end),
      source,
    );
    assert.deepEqual(
      root.descendantsOfType("unexpected_end_tag").map((n) => n.text),
      stray,
      source,
    );
    if (target === "div") {
      const form = root.descendantsOfType("element")[0];
      assert.equal(form.childForFieldName("end_tag"), null);
      assert.equal(form.endIndex, element?.endIndex);
      assert.deepEqual(
        element?.descendantsOfType("misnested_end_tag").map((n) => n.text),
        ["</form>"],
      );
    }
  }
  for (const { source, stray } of [
    { source: "<p><a><form>x</form></a>", stray: [] },
    { source: "<p><b><form><i>x</form>y</b>", stray: [] },
    { source: "<form><p><b><p>t</form>x</p>", stray: [] },
    {
      source: "<template><p><a><form>x</form></a></template>",
      stray: ["</a>"],
    },
  ]) {
    const root = createParser().parse(source).rootNode;
    assert.ok(!root.hasError, source);
    assert.deepEqual(
      root.descendantsOfType("unexpected_end_tag").map((n) => n.text),
      stray,
      source,
    );
  }
});

test("a new list item can close an ancestor across a removed form", () => {
  for (const [list, first, second] of [
    ["ul", "li", "li"],
    ["dl", "dt", "dd"],
  ]) {
    const source = `<${list}><${first}><form><span></form><${second}>x</${list}>`;
    const root = createParser().parse(source).rootNode;
    assert.ok(!root.hasError, source);
    const parent = root.descendantsOfType("element")[0];
    assert.deepEqual(
      parent.namedChildren
        .filter((n) => n.type === "element")
        .map((n) => n.childForFieldName("start_tag")?.text),
      [`<${first}>`, `<${second}>`],
      source,
    );
  }
});

test("a form end in SVG updates the HTML form pointer only when HTML rules process it", () => {
  for (const { source, expectedEnds, expectedIssues } of [
    {
      source: "<form><svg><desc></form></desc></svg><form>X</form>",
      expectedEnds: [undefined, 44],
      expectedIssues: [["unexpected_end_tag", 17]],
    },
    {
      source: "<form><svg><form></form></svg><form>X</form><form>Y</form>",
      expectedEnds: [37, 17, 51],
      expectedIssues: [["unexpected_start_tag", 30]],
    },
  ]) {
    const root = createParser().parse(source).rootNode;
    assert.ok(!root.hasError, source);
    assert.deepEqual(
      root
        .descendantsOfType("element")
        .filter((n) => n.childForFieldName("start_tag")?.text === "<form>")
        .map((n) => n.childForFieldName("end_tag")?.startIndex),
      expectedEnds,
      source,
    );
    assert.deepEqual(
      root
        .descendantsOfType(["unexpected_start_tag", "unexpected_end_tag"])
        .map((n) => [n.type, n.startIndex]),
      expectedIssues,
      source,
    );
  }
});

test("the first matching arbitrary end tag closes the nearest open element", () => {
  for (const [opening, child, end] of [
    ["x-a", "x-b", "X-A"],
    ["other", "inner", "OTHER"],
    [
      `x-${"a".repeat(2048)}x`,
      `x-${"a".repeat(2048)}y`,
      `X-${"a".repeat(2048)}x`,
    ],
  ]) {
    const start = `<${opening}><${child}>`;
    const firstEnd = `</${end}>`;
    const tail = `</${child}></${opening}>`;
    const root = createParser().parse(start + firstEnd + tail).rootNode;
    assert.ok(!root.hasError);
    const [outer, inner] = root.descendantsOfType("element");
    assert.equal(outer.childForFieldName("end_tag")?.startIndex, start.length);
    assert.equal(inner.endIndex, start.length);
    assert.deepEqual(
      root.descendantsOfType("unexpected_end_tag").map((n) => n.text),
      [`</${child}>`, `</${opening}>`],
    );
  }
  const root = createParser().parse("<x-a><X-A></x-A></x-a></x-A>").rootNode;
  assert.ok(!root.hasError);
  assert.deepEqual(
    root
      .descendantsOfType("element")
      .map((node) => node.childForFieldName("end_tag")?.startIndex),
    [16, 10],
  );
  assert.equal(root.descendantsOfType("unexpected_end_tag")[0]?.startIndex, 22);
});

test("arbitrary ends respect HTML text, attributes, foreign content and implied boundaries", () => {
  for (const body of [
    '<b title="</x-a>"></b><!-- </x-a> -->',
    '<script><!--<script></script>"</x-a>"--></script>',
    "<textarea>&amp;</x-a></textarea>",
    "<svg><x-a/><![CDATA[</x-a>]]></svg>",
  ]) {
    const source = `<x-a>${body}ok</x-a></x-a>`;
    const root = createParser().parse(source).rootNode;
    const outer = root.descendantsOfType("element")[0];
    assert.ok(!root.hasError);
    assert.equal(
      outer.childForFieldName("end_tag")?.startIndex,
      7 + body.length,
    );
    assert.equal(
      root.descendantsOfType("unexpected_end_tag")[0]?.startIndex,
      outer.endIndex,
    );
  }
  const root = createParser().parse("<p><x-a><div></div></x-a>").rootNode;
  assert.ok(!root.hasError);
  assert.equal(root.descendantsOfType("missing_end_tag")[0]?.startIndex, 8);
  assert.equal(root.descendantsOfType("unexpected_end_tag")[0]?.startIndex, 19);
});

test("refilling a closing plan preserves missing ends at an ancestor and later siblings", () => {
  const depth = 1200;
  const nested = "<x-a>".repeat(depth + 1);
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

test("legacy named references followed by a letter or equals sign stay literal only in the attribute", () => {
  const spelling = "&notit; &not= &notin;";
  const source = `<!doctype html><p title="${spelling}">${spelling}</p>`;
  const root = createParser().parse(source).rootNode;
  assert.ok(!root.hasError);
  const value = root.descendantsOfType("attribute_value")[0];
  assert.deepEqual(
    value.descendantsOfType("character_reference").map((node) => node.text),
    ["&notin;"],
  );
  const paragraph = root.descendantsOfType("element")[0];
  const references = paragraph.namedChildren.filter(
    (node) => node.type === "character_reference",
  );
  assert.deepEqual(
    references.map((node) => node.text),
    ["&not", "&not", "&notin;"],
  );
  assert.deepEqual(
    references.map(
      (node) => node.descendantsOfType("missing_reference_semicolon").length,
    ),
    [1, 1, 0],
  );
});

test("appending digits or completing a longer name can repair a reference at EOF", () => {
  const parser = createParser();
  for (const [prefix, reason, completion] of [
    ["&#00", "null_character_reference", "65;"],
    ["&#xD800", "surrogate_character_reference", "0;"],
    ["&#xFFFF", "noncharacter_character_reference", "0;"],
    ["&#128", "control_character_reference", "0;"],
    ["&noti", "missing_reference_semicolon", "n;"],
  ]) {
    for (const [suffix, outcome] of [
      ["", "incomplete_syntax"],
      ["!", "invalid_syntax"],
      [completion, undefined],
    ]) {
      const input = `<p>${prefix}${suffix}`;
      const node = parser.parse(input).rootNode.descendantsOfType(reason)[0];
      assert.equal(node?.parent?.type, outcome, input);
    }
  }
  for (const [reference, reason] of [
    ["&#x1FFFE", "noncharacter_character_reference"],
    ["&#1114112", "character_reference_outside_unicode_range"],
    ["&notiz", "missing_reference_semicolon"],
  ]) {
    const node = parser
      .parse(`<p>${reference}`)
      .rootNode.descendantsOfType(reason)[0];
    assert.equal(node?.parent?.type, "invalid_syntax", reference);
  }
});

test("only the first encoding attribute controls HTML integration inside MathML", () => {
  for (const [first, duplicate, integrates] of [
    ["text&sol;html", "text/xml", true],
    ["text/xml", "text&sol;html", false],
  ]) {
    const source =
      `<!doctype html><math><annotation-xml encoding="${first}" ENCODING="${duplicate}">` +
      "<image/></annotation-xml></math><image>";
    const root = createParser().parse(source).rootNode;
    assert.ok(!root.hasError);
    assert.deepEqual(
      root.descendantsOfType("duplicate_attribute").map((node) => node.text),
      ["ENCODING"],
    );
    const inside = source.indexOf("<image") + 1;
    const outside = source.lastIndexOf("<image") + 1;
    assert.deepEqual(
      root
        .descendantsOfType("unexpected_image_start_tag")
        .map((node) => node.startIndex),
      integrates ? [inside, outside] : [outside],
    );
  }
});
