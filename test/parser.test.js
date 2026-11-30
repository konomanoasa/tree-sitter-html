import assert from "node:assert/strict";
import { test } from "node:test";
import { createParser } from "./support/parser.js";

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

test("start tags close the current element only within the relevant HTML scope", () => {
  for (const [outer, current, next, closes, missing] of [
    ["div", "p", "summary", true, true],
    ["ruby", "p", "rt", true, true],
    ["div", "p", "rt", false, false],
    ["ruby", "rtc", "rt", false, false],
    ["ruby", "rtc", "rb", true, true],
    ["select", "p", "option", true, true],
    ["select", "optgroup", "option", false, false],
    ["div", "nobr", "nobr", true, true],
  ]) {
    const prefix = `<${outer}><${current}>x`;
    const source = `${prefix}<${next}>y`;
    const root = createParser().parse(source).rootNode;
    assert.ok(!root.hasError, source);
    const element = root
      .descendantsOfType("element")
      .find((n) => n.childForFieldName("start_tag")?.text === `<${current}>`);
    assert.ok(element, source);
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

test("formatting markers keep both written anchors around the inner link", () => {
  for (const marker of ["applet", "marquee", "object", "template"]) {
    const source = `<a><${marker}><a>x</a></${marker}></a>`;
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
    ["b", "section", false],
    ["font", "section", false],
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
