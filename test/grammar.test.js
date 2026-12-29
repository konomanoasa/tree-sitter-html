import assert from "node:assert/strict";
import { test } from "node:test";
import { createParser, longPrefix } from "./support/parser.js";

test("Markup delimiters occupy one anonymous leaf per character across a surrogate pair", () => {
  const parser = createParser();
  const source =
    "<!DOCTYPE html><?p?><html><svg><![CDATA[😀]]><g/></svg></html>";
  const root = parser.parse(source).rootNode;
  assert.equal(root.hasError, false, root.toString());
  for (const match of source.matchAll(/[<>!?/[\]]/g)) {
    const start = match.index;
    const leaf = root.descendantForIndex(start, start + 1);
    assert.deepEqual(
      [leaf.type, leaf.isNamed, leaf.startIndex, leaf.endIndex],
      [match[0], false, start, start + 1],
    );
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

test("recovery reasons own each written delimiter directly at its source position", () => {
  const parser = createParser();
  for (const [before, spelling, after, reason] of [
    ["", "<", "", "eof_before_tag_name"],
    ["", "</", "", "eof_before_tag_name"],
    ["", "<", " x", "invalid_first_character_of_tag_name"],
    ["", "</", "!x>", "invalid_first_character_of_tag_name"],
    ["a", "</>", "b", "missing_end_tag_name"],
    ["</body>", "<", "br>", "content_after_body"],
    ["<p", "/", " a>", "unexpected_solidus_in_tag"],
    ["<p", "/", ">", "non_void_element_trailing_solidus"],
    ["<p></p", "/", ">", "end_tag_with_trailing_solidus"],
    ["", "<!", "doc", "incorrectly_opened_comment"],
    ["", "<!", "[CDATA[x]]>", "cdata_in_html_content"],
    ["<!--", ">", "", "abrupt_closing_of_empty_comment"],
    ["<!--", "->", "", "abrupt_closing_of_empty_comment"],
    ["<!--x", "<!--", "y-->", "nested_comment"],
    ["<!--x", "<!-", "-->", "nested_comment"],
    ["<?", ">", "", "invalid_first_character_of_processing_instruction_target"],
  ]) {
    const source = before + spelling + after;
    const root = parser.parse(source).rootNode;
    assert.ok(!root.hasError, source);
    const node = root.descendantsOfType(reason)[0];
    assert.equal(node?.text, spelling, source);
    assert.deepEqual(
      node.children.map((child) => [
        child.type,
        child.isNamed,
        child.childCount,
        child.startIndex,
        child.endIndex,
      ]),
      (["<!--", "->"].includes(spelling) ? [spelling] : [...spelling]).map(
        (part, index) => [
          part,
          false,
          0,
          before.length + index,
          before.length + index + part.length,
        ],
      ),
      source,
    );
  }
});

test("whitespace inside a delimiter prevents it from matching across the gap", () => {
  const parser = createParser();
  for (const [source, type, expected] of [
    ["< /p>", "invalid_first_character_of_tag_name", "<"],
    ["<svg/ >", "unexpected_solidus_in_tag", "/"],
    ["<! DOCTYPE html>", "incorrectly_opened_comment", "<!"],
    ["<!- ->", "incorrectly_opened_comment", "<!"],
    ["<!--x-- >", "comment_text", "x-- >"],
    ["< ?x?>", "invalid_first_character_of_tag_name", "<"],
    ["<?x ? >", "processing_data", "? "],
    ["<svg><![CDATA [x]]>", "incorrectly_opened_comment", "<!"],
    ["<svg><![CDATA[x] ]>", "cdata_text", "x] ]>"],
    ["& #65;", "text", "& #65;"],
    ["&# x41;", "character_reference", "&#"],
    ["&#x 41;", "character_reference", "&#x"],
  ]) {
    const root = parser.parse(source).rootNode;
    assert.ok(!root.hasError, source);
    assert.equal(root.descendantsOfType(type)[0]?.text, expected, source);
  }
});

test("literal ampersands remain inside a single text leaf in content, RCDATA, attribute values and document tails", () => {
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
      [["&x&", 0]],
      source,
    );
  }
});

test("an ampersand splits text only when it introduces a reference", () => {
  const root = createParser().parse(
    '<p a="abc&foo bar&amp;b">abc&foo bar&#x0041;z</p>',
  ).rootNode;
  assert.ok(!root.hasError);
  assert.deepEqual(
    root
      .descendantsOfType(["attribute_text", "text", "character_reference"])
      .map((n) => [n.type, n.text]),
    [
      ["attribute_text", "abc&foo bar"],
      ["character_reference", "&amp;"],
      ["attribute_text", "b"],
      ["text", "abc&foo bar"],
      ["character_reference", "&#x0041;"],
      ["text", "z"],
    ],
  );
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
    ["<svg><![cdata[x]]></svg>", "invalid_syntax"],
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
      assert.equal(
        root.descendantsOfType("unexpected_solidus_in_tag").length,
        0,
        source,
      );
    }
    const source = `<!doctype html><svg a=v${part}/>x</svg>`;
    const svg = parser.parse(source).rootNode.descendantsOfType("element")[0];
    assert.equal(svg.childForFieldName("end_tag")?.text, "</svg>", source);
  }
});

test("the first matching arbitrary end tag closes the nearest open element", () => {
  for (const [opening, child, end] of [
    ["x-a", "x-b", "X-A"],
    ["other", "inner", "OTHER"],
    [`x-${longPrefix}x`, `x-${longPrefix}y`, `X-${longPrefix}x`],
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
  for (const { source, index, text, stray } of [
    {
      source: "<p><x-a><div></div></x-a>",
      index: 1,
      text: "<x-a><div></div></x-a>",
      stray: [],
    },
    {
      source:
        "<x-a><table><colgroup><<template><x-b></colgroup></x-b></template></table></x-a>",
      index: 4,
      text: "<x-b></colgroup></x-b>",
      stray: ["</colgroup>"],
    },
  ]) {
    const root = createParser().parse(source).rootNode;
    assert.ok(!root.hasError, source);
    assert.deepEqual(root.descendantsOfType("missing_end_tag"), [], source);
    assert.deepEqual(
      root.descendantsOfType("unexpected_end_tag").map((node) => node.text),
      stray,
      source,
    );
    assert.equal(root.descendantsOfType("element")[index]?.text, text, source);
  }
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
    ["APPLICATION&#x2f;XHTML&plus;XML", "text/xml", true],
    ["text&#47html", "text/xml", true],
    ["text/xml", "text&sol;html", false],
  ]) {
    const source =
      `<!doctype html><math><annotation-xml e=">" encoding="${first}" ENCODING="${duplicate}">` +
      "<br></annotation-xml></math><br>";
    const root = createParser().parse(source).rootNode;
    assert.ok(!root.hasError);
    assert.deepEqual(
      root.descendantsOfType("duplicate_attribute").map((node) => node.text),
      ["ENCODING"],
    );
    const end = source.indexOf("</annotation-xml");
    assert.deepEqual(
      root.descendantsOfType("missing_end_tag").map((node) => node.startIndex),
      integrates ? [] : [end],
    );
  }
});

test("document declarations leave paragraph and table boundaries unchanged", () => {
  const markup = "<p>x<table></table>y";
  for (const prefix of [
    "",
    "<!doctype html>",
    '<!doctype HTML PUBLIC "legacy">',
    "<!DOCTYPE something>",
  ]) {
    const root = createParser().parse(prefix + markup).rootNode;
    assert.ok(!root.hasError);
    const body = root
      .childForFieldName("document_element")
      ?.childForFieldName("body");
    assert.deepEqual(
      body?.namedChildren.map((n) => [
        n.type,
        n.text,
        n.startIndex - prefix.length,
        n.endIndex - prefix.length,
      ]),
      [
        ["element", "<p>x", 0, 4],
        ["element", "<table></table>", 4, 19],
        ["text", "y", 19, 20],
      ],
    );
  }
});

test("required ends keep their children, including nested copies of the same name", () => {
  for (const body of [
    "<a><a>x</a></a>",
    "<form><form></form></form>",
    "<h1><h2>x</h2></h1>",
    "<select><select>x</select></select>",
    "<p><b>x<table></table></b></p>",
    "<x-a><section><x-a></x-a></section></x-a>",
    "<table><div><tr></tr></div></table>",
    "<svg><div><br/></div></svg>",
    "<svg><foreignObject><div><br></div></foreignObject></svg>",
    "<math><annotation-xml><svg><desc><br></desc></svg></annotation-xml></math>",
    "<math><mi><malignmark/><br></mi></math>",
    "<table><form><form></form></form></table>",
    "<ruby><rtc><rp>x</rp></rtc></ruby>",
  ]) {
    const root = createParser().parse(`<!doctype html>${body}`).rootNode;
    assert.ok(!root.hasError, body);
    assert.deepEqual(root.descendantsOfType("syntax_issue"), [], body);
    assert.equal(root.descendantsOfType("element")[0]?.text, body);
  }
});

test("a paragraph end at its parent boundary depends on the direct parent", () => {
  for (const name of [
    "a",
    "audio",
    "del",
    "ins",
    "map",
    "noscript",
    "video",
    "x-card",
    "div",
    "font-face",
    "x",
  ]) {
    const start = `<!doctype html><body><${name}><p>x`;
    const root = createParser().parse(`${start}</${name}>`).rootNode;
    assert.ok(!root.hasError, name);
    const allowed = ["div", "font-face", "x"].includes(name);
    assert.deepEqual(
      root
        .descendantsOfType("missing_end_tag")
        .map((n) => [n.startIndex, n.endIndex, n.parent?.type]),
      allowed ? [] : [[start.length, start.length, "invalid_syntax"]],
      name,
    );
  }
});

test("only chains of optional endings can precede a sibling start", () => {
  for (const { source, elements } of [
    {
      source: "<ul><li><p>A<li>B</ul>",
      elements: ["<li><p>A", "<p>A", "<li>B"],
    },
    {
      source: "<ul><li><b>A<li>B</b></ul>",
      elements: ["<li><b>A<li>B</b>", "<b>A<li>B</b>", "<li>B"],
    },
    {
      source: "<ruby><rt>x<rp>y<rt>z</ruby>",
      elements: ["<rt>x", "<rp>y", "<rt>z"],
    },
    { source: "<dl><dt>x<dd>y</dl>", elements: ["<dt>x", "<dd>y"] },
    {
      source: "<select><optgroup><option>x<hr></select>",
      elements: ["<optgroup><option>x", "<option>x", "<hr>"],
    },
    {
      source: "<table><caption>X <col><tr><td>Y</table>",
      elements: ["<caption>X ", "<col>", "<tr><td>Y", "<td>Y"],
    },
  ]) {
    const root = createParser().parse(`<!doctype html>${source}`).rootNode;
    assert.ok(!root.hasError, source);
    assert.deepEqual(root.descendantsOfType("syntax_issue"), [], source);
    assert.deepEqual(
      root
        .descendantsOfType("element")
        .slice(1)
        .map((n) => n.text),
      elements,
      source,
    );
  }
});

test("each run of cells without a row has a single zero-width issue on its table or group", () => {
  for (const [group, between] of [
    ["", "<tr><td>X</tbody>"],
    ["", "<div></div>"],
    ["", "<"],
    ["tbody", " x"],
    ["thead", "&amp;"],
    ["tfoot", "<tr></tr>"],
  ]) {
    const prefix = `<!doctype html><table>${group ? `<${group}>` : ""}`;
    const cells = `<td>A</td> &Tab;<!--c--><th>B</th>${between}`;
    const source = `${prefix + cells}<td>C${group ? `</${group}>` : ""}</table>`;
    const root = createParser().parse(source).rootNode;
    assert.ok(!root.hasError, source);
    assert.deepEqual(
      root
        .descendantsOfType("missing_row_start_tag")
        .map((n) => [
          n.startIndex,
          n.endIndex,
          n.parent?.parent?.parent?.startIndex,
        ]),
      [prefix.length, prefix.length + cells.length].map((index) => [
        index,
        index,
        prefix.lastIndexOf("<"),
      ]),
      source,
    );
  }
});

test("only the first forbidden content in each document tail receives an issue", () => {
  for (const [tail, expected] of [
    [" <!--x-->&Tab;&#32;x<b>z</b>", "x"],
    ["&amp;y", "&amp;"],
    ["<div>x</div>y", "<"],
    ["<frameset></frameset>", "<"],
    ["<!--ok-->", ""],
    ["&NewLine;", ""],
  ]) {
    for (const prefix of ["<!doctype html></body>", "<!doctype html></html>"]) {
      const root = createParser().parse(prefix + tail).rootNode;
      assert.ok(!root.hasError, tail);
      assert.deepEqual(
        root.descendantsOfType("content_after_body").map((n) => n.text),
        expected ? [expected] : [],
        tail,
      );
    }
  }
});

test("unfinished tail markup and whitespace references can be completed at EOF", () => {
  for (const [prefix, completion] of [
    ["<", "!---->"],
    ["</", "html>"],
    ["&", "Tab;"],
    ["&NewL", "ine;"],
    ["&#3", "2;"],
    ["&#x2", "0;"],
  ]) {
    for (const suffix of ["", completion]) {
      const source = `<!doctype html></body>${prefix}${suffix}`;
      const root = createParser().parse(source).rootNode;
      assert.ok(!root.hasError, source);
      assert.deepEqual(
        root.descendantsOfType("content_after_body").map((n) => n.parent?.type),
        suffix ? [] : ["incomplete_syntax"],
        source,
      );
    }
  }
});
