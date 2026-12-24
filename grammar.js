const specialKinds = [
  "void",
  "table",
  "group",
  "colgroup",
  "foreign",
  "raw",
  "rcdata",
  "script",
];
const impliedKinds = ["html", "head", "body", "tbody", "colgroup"];
const digits = Array.from({ length: 8 }, (_, i) => i);

const numericIssues = {
  ref_null: "null_character_reference",
  ref_surrogate: "surrogate_character_reference",
  ref_large: "character_reference_outside_unicode_range",
  ref_noncharacter: "noncharacter_character_reference",
  ref_control: "control_character_reference",
};
const numericProblems = {};
for (const [key, reason] of Object.entries(numericIssues)) {
  numericProblems[key] = ["invalid_syntax", reason, "reference_digits"];
  if (key !== "ref_large")
    numericProblems[`${key}_prefix`] = [
      "incomplete_syntax",
      reason,
      "reference_digits",
    ];
}

function delimiter(symbol) {
  return (token) => alias(token, symbol);
}

const problems = {
  resumed_start: ["invalid_syntax", "content_after_body", delimiter("<")],
  resumed_prefix: ["incomplete_syntax", "content_after_body", delimiter("<")],
  first_bad_pi: [
    "invalid_syntax",
    "invalid_first_character_of_processing_instruction_target",
    (_, $) => $.processing_target,
  ],
  control_source: ["invalid_syntax", "control_character_in_input_stream"],
  noncharacter_source: ["invalid_syntax", "noncharacter_in_input_stream"],
  loose_solidus: [
    "invalid_syntax",
    "unexpected_solidus_in_tag",
    delimiter("/"),
  ],
  unfinished_open: ["incomplete_syntax", "eof_before_tag_name", () => "<"],
  unfinished_end_open: [
    "incomplete_syntax",
    "eof_before_tag_name",
    () => seq("<", "/"),
  ],
  invalid_open: [
    "invalid_syntax",
    "invalid_first_character_of_tag_name",
    () => "<",
  ],
  empty_end_name: [
    "invalid_syntax",
    "missing_end_tag_name",
    (token) => seq(token, "<", "/", ">"),
  ],
  bad_end_open: [
    "invalid_syntax",
    "invalid_first_character_of_tag_name",
    (token) => seq(token, "<", "/"),
  ],
  invalid_doctype: [
    "invalid_syntax",
    "invalid_doctype_name",
    (_, $) => $.doctype_name,
  ],
  doctype_name_prefix: [
    "incomplete_syntax",
    "invalid_doctype_name",
    "doctype_name",
  ],
  doctype_junk: [
    "invalid_syntax",
    "invalid_sequence_after_doctype_name",
    (_, $) => $.doctype_text,
  ],
  doctype_keyword_prefix: [
    "incomplete_syntax",
    "invalid_sequence_after_doctype_name",
    "doctype_text",
  ],
  doctype_trailing: [
    "invalid_syntax",
    "unexpected_doctype_content",
    (_, $) => $.doctype_text,
  ],
  doctype_unquoted: [
    "invalid_syntax",
    "unquoted_doctype_identifier",
    (_, $) => $.doctype_text,
  ],
  id_missing: ["invalid_syntax", "missing_doctype_identifier"],
  id_eof: ["incomplete_syntax", "missing_doctype_identifier"],
  id_gap: ["invalid_syntax", "missing_whitespace_before_doctype_identifier"],
  id_quote_absent: ["invalid_syntax", "missing_doctype_identifier_quote"],
  id_quote_eof: ["incomplete_syntax", "missing_doctype_identifier_quote"],
  missing_row: ["invalid_syntax", "missing_row_start_tag"],
  missing_row_prefix: ["incomplete_syntax", "missing_row_start_tag"],
  null_source: ["invalid_syntax", "unexpected_null_character"],
  decode_error: ["invalid_syntax", "invalid_encoding"],
  bare_invalid: [
    "invalid_syntax",
    "unexpected_character_in_unquoted_attribute_value",
    "attribute_text",
  ],
  attr_gap: ["invalid_syntax", "missing_whitespace_between_attributes"],
  attr_invalid: [
    "invalid_syntax",
    "unexpected_character_in_attribute_name",
    "attribute_name_text",
  ],
  attr_equals: [
    "invalid_syntax",
    "unexpected_equals_sign_before_attribute_name",
    "attribute_name_text",
  ],
  doctype_name_eof: ["incomplete_syntax", "missing_doctype_name"],
  doctype_name_absent: ["invalid_syntax", "missing_doctype_name"],
  doctype_gap: ["invalid_syntax", "missing_whitespace_before_doctype_name"],
  bogus_declaration: [
    "invalid_syntax",
    "incorrectly_opened_comment",
    (token) => seq(token, "<", "!"),
  ],
  declaration_prefix: [
    "incomplete_syntax",
    "incorrectly_opened_comment",
    (token) => seq(token, "<", "!"),
  ],
  bogus_cdata: [
    "invalid_syntax",
    "cdata_in_html_content",
    (token) => seq(token, "<", "!"),
  ],
  reserved_pi: [
    "invalid_syntax",
    "disallowed_processing_instruction_target",
    "processing_target",
  ],
  bad_pi: [
    "invalid_syntax",
    "invalid_processing_instruction_target",
    (_, $) => $.processing_target,
  ],
  cdata_eof: ["incomplete_syntax", "missing_cdata_close"],
  end_solidus: [
    "invalid_syntax",
    "end_tag_with_trailing_solidus",
    delimiter("/"),
  ],
  doctype_absent: ["invalid_syntax", "missing_doctype"],
  doctype_eof: ["incomplete_syntax", "missing_doctype"],
  comment_eof: ["incomplete_syntax", "missing_comment_close"],
  script_eof: ["incomplete_syntax", "eof_in_script_html_comment_like_text"],
  comment_abrupt: [
    "invalid_syntax",
    "abrupt_closing_of_empty_comment",
    (token) => seq(token, choice("->", ">")),
  ],
  comment_incorrect: [
    "invalid_syntax",
    "incorrectly_closed_comment",
    (token) => seq(token, "--!>"),
  ],
  comment_nested: [
    "invalid_syntax",
    "nested_comment",
    (token, $) =>
      choice(
        seq(token, "<!--"),
        seq($._comment_nested_one_dash, "<", "!", "-"),
        seq($._comment_nested_no_dash, "<", "!"),
      ),
  ],
  pi_gap: [
    "invalid_syntax",
    "missing_whitespace_before_processing_instruction_data",
  ],
  pi_trailing_question: [
    "invalid_syntax",
    "trailing_question_mark_in_processing_instruction_data",
    "processing_data",
  ],
  pi_eof: ["incomplete_syntax", "eof_in_processing_instruction"],
  slash_invalid: [
    "invalid_syntax",
    "non_void_element_trailing_solidus",
    delimiter("/"),
  ],
  quote_eof: ["incomplete_syntax", "missing_attribute_quote"],
  tag_eof: ["incomplete_syntax", "missing_tag_close"],
  value_eof: ["incomplete_syntax", "missing_attribute_value"],
  value_absent: ["invalid_syntax", "missing_attribute_value"],
  semicolon_eof: ["incomplete_syntax", "missing_reference_semicolon"],
  semicolon_absent: ["invalid_syntax", "missing_reference_semicolon"],
  digits_eof: ["incomplete_syntax", "missing_reference_digits"],
  digits_absent: ["invalid_syntax", "missing_reference_digits"],
  ref_unknown: [
    "invalid_syntax",
    "unknown_named_character_reference",
    "reference_name",
  ],
  missing_end: ["invalid_syntax", "missing_end_tag"],
  unfinished_element: ["incomplete_syntax", "missing_end_tag"],
  ...numericProblems,
};

function issue($, name) {
  return field("issue", alias($[`_${name}_issue`], $.syntax_issue));
}
// Keep the zero-width marker outside the issue range.
function markedIssue($, name) {
  return seq($[`_${name}`], issue($, name));
}
function issueRules(name, outcome, reason) {
  return {
    [`_${name}_issue`]: ($) => alias($[`_${name}_outcome`], $[outcome]),
    [`_${name}_outcome`]: reason,
  };
}
function prefixIssueRules(name, reason) {
  return {
    [`_${name}_outcome`]: reason,
    [`_${name}_issue`]: ($) =>
      choice(
        alias($[`_${name}_outcome`], $.invalid_syntax),
        alias($[`_${name}_unfinished`], $.incomplete_syntax),
      ),
    [`_${name}_unfinished`]: ($) => seq($[`_${name}_prefix`], reason($)),
  };
}
function splitLexeme($, ...parts) {
  return choice($._fragment_whole, seq(...parts, $._fragment_end));
}
function textFragments($, type) {
  return repeat1(
    choice(alias($._fragment_text, $[type]), ...sourceProblems($)),
  );
}
function problemRules(key, spec) {
  const [outcome, reason, source] = spec;
  const token = `_${key}`;
  const inner = `_${key}_reason`;
  const result = issueRules(key, outcome, ($) =>
    alias($[source ? inner : token], $[reason]),
  );
  if (!source) return result;
  return {
    ...result,
    [inner]: ($) =>
      typeof source === "function"
        ? source($[token], $)
        : alias($[token], $[source]),
  };
}

function reference($, begin) {
  const end = choice(
    ";",
    issue($, "semicolon_eof"),
    issue($, "semicolon_absent"),
    issue($, "decode_error"),
  );
  return seq(
    begin,
    choice(
      seq(
        "&",
        choice(
          field("name", alias($._ref_name, $.reference_name)),
          issue($, "ref_unknown"),
        ),
        end,
      ),
      seq(
        choice("&#", "&#x", "&#X"),
        choice(
          seq(
            choice(
              field("digits", alias($._ref_digits, $.reference_digits)),
              ...Object.keys(numericProblems).map((key) => issue($, key)),
            ),
            end,
          ),
          issue($, "digits_eof"),
          issue($, "digits_absent"),
          issue($, "decode_error"),
        ),
      ),
    ),
  );
}

function characterProblems($) {
  return ["null_source", "control_source", "noncharacter_source"].map((key) =>
    issue($, key),
  );
}

function sourceProblems($) {
  return [issue($, "decode_error"), ...characterProblems($)];
}

function contentRun(...nodes) {
  return prec.right(repeat1(choice(...nodes)));
}

function sectionItems($, ...children) {
  return repeat(
    choice(
      contentRun(alias($._space, $.text), $._misc, ...children),
      issue($, "decode_error"),
      $._undecoded_open,
      issue($, "doctype"),
      issue($, "empty_end_name"),
      issue($, "ignored"),
      issue($, "stray"),
    ),
  );
}

function bodyItems($, kind) {
  const nodes = [
    $._child,
    $.comment,
    $.bogus_comment,
    $.processing_instruction,
    $.character_reference,
    $.text,
  ];
  const issues = [
    issue($, "empty_end_name"),
    issue($, "doctype"),
    issue($, "stray"),
    issue($, "ignored"),
    ...sourceProblems($),
    $._undecoded_open,
    $._faulty_open,
  ];
  if (kind === "foreign") nodes.push($.cdata_section);
  if (kind === "table") nodes.push($.implied_tbody, $.implied_colgroup);
  if (kind === "table" || kind === "group")
    issues.push(issue($, "missing_row"), issue($, "missing_row_prefix"));
  if (kind === "tail") issues.push(issue($, "trailing"));
  return repeat(choice(contentRun(...nodes), ...issues));
}

function attribute($, duplicate, gap) {
  const name = duplicate
    ? issue($, "duplicate")
    : field("name", $.attribute_name);
  return seq(
    ...(gap ? [issue($, "attr_gap")] : []),
    name,
    optional($._assignment),
  );
}
const attributeForms = {
  ordinary: ($) => $.attribute,
  duplicate: ($) => alias($.duplicate_attr, $.attribute),
  adjacent: ($) => alias($.adjacent_attr, $.attribute),
  adjacent_duplicate: ($) => alias($.adjacent_duplicate, $.attribute),
};

function attributeListRules(endTag) {
  const prefix = endTag ? "_end_" : "_";
  const node = ($, form) =>
    endTag ? issue($, `end_${form}`) : attributeForms[form]($);
  const planned = `${prefix}planned_attributes`;
  function later($, plan, spaced, adjacent) {
    return seq(
      plan,
      $[planned],
      choice(seq($._attr_separator, node($, spaced)), node($, adjacent)),
    );
  }
  return {
    [`${prefix}attributes`]: ($) =>
      seq(
        $._attributes_begin,
        optional($[planned]),
        repeat(
          choice(
            seq($._attr_separator, node($, "ordinary")),
            endTag ? node($, "adjacent") : contentRun(node($, "adjacent")),
          ),
        ),
        optional($._attr_separator),
      ),
    [planned]: ($) =>
      choice(
        seq($._plan_plain, $._attr_separator, node($, "ordinary")),
        later($, $._plan_plain, "ordinary", "adjacent"),
        later($, $._plan_duplicate, "duplicate", "adjacent_duplicate"),
      ),
  };
}

function valueParts($, text) {
  return choice(
    contentRun(
      alias(text, $.attribute_text),
      alias($.attribute_reference, $.character_reference),
    ),
    ...sourceProblems($),
  );
}

function quoted(double, single, part, ...unclosed) {
  return [
    ['"', double],
    ["'", single],
  ].map(([quote, text]) =>
    seq(quote, repeat(part(text)), choice(quote, ...unclosed)),
  );
}

function splitName($, key, ...parts) {
  return choice(
    $[`_${key}_full_name`],
    seq(
      $[`_${key}_parts`],
      repeat1(choice(...parts, ...sourceProblems($))),
      $[`_${key}_name_end`],
    ),
  );
}

function doctypePart($, gap, missing, part) {
  return choice(
    seq(
      optional(choice($._space, issue($, gap))),
      choice(part, ...missing.map((key) => issue($, key))),
    ),
    seq($._doctype_failure, optional(part)),
  );
}

function contents($, kind, written = true) {
  const kindToken = $[`_kind_${kind}`];
  const open = written
    ? seq(kindToken, field("start_tag", $.start_tag))
    : kindToken;
  if (kind === "void") return seq(open, $._empty_boundary);
  if (["raw", "script", "rcdata"].includes(kind)) {
    const nodes =
      kind === "rcdata"
        ? [alias($.rcdata_text, $.text), $.character_reference]
        : [alias($._raw_text, $.text)];
    return seq(
      open,
      repeat(choice(contentRun(...nodes), ...sourceProblems($))),
      ...(kind === "script" ? [optional(issue($, "script_eof"))] : []),
      $._boundary,
    );
  }
  const items =
    kind === "head" || kind === "colgroup"
      ? sectionItems($, $._child)
      : bodyItems($, kind);
  return seq(open, items, $._boundary);
}

function matched($, rule, child) {
  return choice(
    child,
    ...digits.map((i) => seq($[`_push_${i}`], $[rule], $[`_pop_${i}`])),
  );
}

function explicit($, begin) {
  return seq(begin, $._matched, $._restore);
}

function documentSection($, name, written) {
  const kind = name === "body" ? "normal" : "head";
  const begin = written ? $[`_explicit_begin_${name}`] : $[`_imply_${name}`];
  return seq(begin, contents($, kind, written), $._element_end, $._restore);
}

export default grammar({
  name: "html",
  extras: () => [],
  externals: ($) => [
    $._error_sentinel,
    $._attributes_begin,
    $._plan_plain,
    $._plan_duplicate,
    $._has_assignment,
    $._foreign_solidus,

    $._begin,
    $._raw_text,
    $._tail_begin,
    $._tail_end,
    $._tail_text,
    $._trailing_prefix,
    $._late_metadata,
    $._unfinished_solidus,
    $._boundary,
    $._empty_boundary,
    $._finished,
    $._matched_end,
    $._stray_end,
    $._ignored_start,
    $._ignored_prefix,
    $._stray_prefix,
    ...["html", "head", "body"].map((kind) => $[`_explicit_begin_${kind}`]),
    ...impliedKinds.map((kind) => $[`_imply_${kind}`]),
    $._restore,
    $._comment_begin,
    $._comment_resume,
    $._comment_content,
    $._comment_nested_one_dash,
    $._comment_nested_no_dash,
    $._pi_begin,
    $._pi_data,
    $._bogus_eof,
    $._bare_begin,
    $._doctype_open,
    $._doctype_name,
    $._undecided_doctype,
    $._system_value,
    $._bad_system_prefix,
    $._system_keyword,
    $._public_keyword,
    $._data_text,
    $._double_text,
    $._single_text,
    $._bare_text,
    $._bogus_text,
    $._id_double_text,
    $._id_single_text,
    $._attr_full_name,
    $._duplicate_prefix,
    $._attr_parts,
    $._attr_name_text,
    $._attr_name_end,
    $._undecoded_begin,
    $._tag_full_name,
    $._tag_parts,
    $._tag_name_text,
    $._tag_name_end,
    $._fragment_whole,
    $._fragment_text,
    $._fragment_end,
    $._bogus_pi,
    $._bogus_pi_target,
    $._cdata_open,
    $._cdata_begin,
    $._cdata_text,
    $._data_reference,
    $._literal_amp,
    $._attr_reference,
    $._space_reference,
    $._ref_name,
    $._ref_digits,
    ...Object.keys(problems).map((key) => $[`_${key}`]),
    ...digits.map((i) => $[`_push_${i}`]),
    ...digits.map((i) => $[`_pop_${i}`]),
    ...["head", "normal", ...specialKinds].map((kind) => $[`_kind_${kind}`]),
  ],
  rules: {
    document: ($) =>
      seq(
        repeat(
          choice(
            contentRun(alias($._space, $.text), $._misc),
            issue($, "decode_error"),
            $._undecoded_open,
            issue($, "empty_end_name"),
          ),
        ),
        choice($.doctype, issue($, "doctype_absent"), issue($, "doctype_eof")),
        sectionItems($),
        field(
          "document_element",
          choice(alias($.explicit_html, $.element), $.implied_html),
        ),
        $._trailing,
      ),
    _element_end: ($) =>
      choice(
        field("end_tag", $.end_tag),
        $._finished,
        issue($, "missing_end"),
        issue($, "unfinished_element"),
      ),
    _document_sections: ($) => seq($._head_section, $._body_section),
    _head_section: ($) =>
      seq(
        sectionItems($),
        field(
          "head",
          choice(alias($.explicit_head, $.element), $.implied_head),
        ),
      ),
    _body_section: ($) =>
      seq(
        sectionItems($, explicit($, $._late_metadata)),
        field(
          "body",
          choice(alias($.explicit_body, $.element), $.implied_body),
        ),
        $._trailing,
        $._boundary,
        $._element_end,
        $._restore,
      ),
    _trailing: ($) => seq($._tail_begin, bodyItems($, "tail"), $._tail_end),
    ...prefixIssueRules("trailing", ($) => $.content_after_body),
    content_after_body: ($) =>
      seq(
        $._tail_text,
        choice(
          $.text,
          $.character_reference,
          ...characterProblems($),
          $._faulty_open,
        ),
      ),
    _undecoded_open: ($) =>
      seq($._undecoded_begin, "<", issue($, "decode_error")),
    _faulty_open: ($) =>
      choice(
        ...["unfinished_open", "unfinished_end_open", "invalid_open"].map(
          (key) => markedIssue($, key),
        ),
      ),
    _misc: ($) =>
      choice(
        alias($.whitespace_reference, $.character_reference),
        $.comment,
        $.bogus_comment,
        $.processing_instruction,
      ),
    explicit_html: ($) =>
      seq(
        $._explicit_begin_html,
        field("start_tag", $.start_tag),
        $._document_sections,
      ),
    implied_html: ($) => seq($._imply_html, $._document_sections),
    explicit_head: ($) => documentSection($, "head", true),
    implied_head: ($) => documentSection($, "head", false),
    explicit_body: ($) => documentSection($, "body", true),
    implied_body: ($) => documentSection($, "body", false),
    implied_tbody: ($) => seq($._imply_tbody, $._matched_group, $._restore),
    implied_colgroup: ($) =>
      seq($._imply_colgroup, $._matched_group, $._restore),
    _matched_group: ($) =>
      matched($, "_matched_group", seq($._group_contents, $._element_end)),
    _group_contents: ($) =>
      choice(contents($, "group", false), contents($, "colgroup", false)),
    ...issueRules("doctype", "invalid_syntax", ($) => $.misplaced_doctype),
    misplaced_doctype: ($) => $.doctype,
    _child: ($) => explicit($, $._begin),
    _matched: ($) => matched($, "_matched", $.element),
    element: ($) =>
      seq(choice(contents($, "normal"), $._special_contents), $._element_end),
    _special_contents: ($) =>
      choice(
        ...specialKinds.map((kind) => contents($, kind)),
        seq(
          $._kind_foreign,
          field("start_tag", alias($.self_foreign, $.start_tag)),
          $._empty_boundary,
        ),
      ),
    start_tag: ($) =>
      seq(
        $._start_markup,
        choice(
          ">",
          seq("/", ">"),
          seq(issue($, "slash_invalid"), ">"),
          issue($, "tag_eof"),
        ),
      ),
    self_foreign: ($) =>
      seq($._start_markup, alias($._foreign_solidus, "/"), ">"),
    ...Object.assign(
      {},
      ...Object.entries(attributeForms).map(([form, node]) => ({
        ...issueRules(`end_${form}`, "invalid_syntax", ($) =>
          alias($[`_end_${form}_attribute`], $.end_tag_with_attributes),
        ),
        [`_end_${form}_attribute`]: node,
      })),
    ),
    ...prefixIssueRules("ignored", ($) => $.unexpected_start_tag),
    unexpected_start_tag: ($) => seq($._ignored_start, $.start_tag),
    ...prefixIssueRules("stray", ($) => $.unexpected_end_tag),
    unexpected_end_tag: ($) => alias($.unmatched_tag, $.end_tag),
    _start_markup: ($) =>
      seq(
        choice("<", issue($, "resumed_start"), issue($, "resumed_prefix")),
        field("name", $.tag_name),
        $._attributes,
      ),
    _end_markup: ($) =>
      seq(
        "<",
        "/",
        field("name", $.tag_name),
        $._end_attributes,
        choice(">", seq(issue($, "end_solidus"), ">"), issue($, "tag_eof")),
      ),
    unmatched_tag: ($) => seq($._stray_end, $._end_markup),
    end_tag: ($) => seq($._matched_end, $._end_markup),
    cdata_section: ($) =>
      seq(
        $._cdata_open,
        "<",
        "!",
        "[",
        alias("CDATA", $.cdata_keyword),
        "[",
        $._cdata_begin,
        optional(alias($._cdata_text, $.cdata_text)),
        repeat(
          seq(
            choice(...sourceProblems($)),
            $._cdata_begin,
            optional(alias($._cdata_text, $.cdata_text)),
          ),
        ),
        choice(seq("]", "]", ">"), issue($, "cdata_eof")),
      ),
    _bogus_pi_open: ($) => seq("<", "?", $._bogus_pi),
    bogus_comment: ($) =>
      choice(
        seq($._bogus_pi_open, issue($, "pi_first_close")),
        seq($._bogus_body, choice(">", $._bogus_eof)),
      ),
    _bogus_body: ($) =>
      seq(
        choice(
          issue($, "bogus_declaration"),
          issue($, "declaration_prefix"),
          issue($, "bad_end_open"),
          issue($, "bogus_cdata"),
          seq("<", choice("/", "!")),
          seq(
            $._bogus_pi_open,
            choice(
              markedIssue($, "first_bad_pi"),
              issue($, "reserved_pi"),
              issue($, "decode_error"),
              seq(
                field("target", alias($._bogus_pi_target, $.processing_target)),
                choice(markedIssue($, "bad_pi"), issue($, "decode_error")),
              ),
            ),
          ),
        ),
        repeat(
          choice(alias($._bogus_text, $.comment_text), ...sourceProblems($)),
        ),
      ),
    ...issueRules("pi_first_close", "invalid_syntax", ($) =>
      alias(
        $._pi_close_delimiter,
        $.invalid_first_character_of_processing_instruction_target,
      ),
    ),
    _pi_close_delimiter: () => ">",
    tag_name: ($) =>
      splitName($, "tag", alias($._tag_name_text, $.tag_name_text)),
    _space: () => /[ \t\n\f\r]+/,
    ...attributeListRules(false),
    ...attributeListRules(true),
    _attr_separator: ($) =>
      repeat1(
        choice(
          $._space,
          $._undecoded_word,
          issue($, "loose_solidus"),
          alias($._unfinished_solidus, "/"),
        ),
      ),
    _undecoded_word: ($) =>
      seq($._undecoded_begin, optional(issue($, "decode_error"))),
    attribute: ($) => attribute($, false, false),
    duplicate_attr: ($) => attribute($, true, false),
    adjacent_attr: ($) => attribute($, false, true),
    adjacent_duplicate: ($) => attribute($, true, true),
    ...prefixIssueRules("duplicate", ($) => $.duplicate_attribute),
    duplicate_attribute: ($) => $.attribute_name,
    attribute_name: ($) =>
      splitName(
        $,
        "attr",
        alias($._attr_name_text, $.attribute_name_text),
        issue($, "attr_equals"),
        issue($, "attr_invalid"),
      ),
    _assignment: ($) =>
      seq(
        $._has_assignment,
        optional($._space),
        "=",
        optional($._space),
        choice(
          field("value", $.attribute_value),
          issue($, "value_eof"),
          issue($, "value_absent"),
        ),
      ),
    attribute_value: ($) =>
      choice(
        ...quoted(
          $.double_text,
          $.single_text,
          (text) => valueParts($, text),
          issue($, "quote_eof"),
        ),
        seq(
          $._bare_begin,
          repeat1(choice(valueParts($, $.bare_text), issue($, "bare_invalid"))),
        ),
      ),
    character_reference: ($) => reference($, $._data_reference),
    whitespace_reference: ($) => reference($, $._space_reference),
    attribute_reference: ($) => reference($, $._attr_reference),
    ...Object.assign(
      {},
      ...Object.entries(problems).map(([key, spec]) => problemRules(key, spec)),
    ),
    _ampersand: () => /&/,
    text: ($) => contentRun($._data_text, $._literal_amp),
    rcdata_text: ($) => contentRun($._raw_text, $._ampersand),
    double_text: ($) => contentRun($._double_text, $._ampersand),
    single_text: ($) => contentRun($._single_text, $._ampersand),
    bare_text: ($) => contentRun($._bare_text, $._ampersand),
    doctype: ($) => seq($._doctype_markup, choice(">", issue($, "tag_eof"))),
    _doctype_markup: ($) =>
      seq(
        $._doctype_open,
        "<",
        "!",
        alias(/doctype/i, $.doctype_keyword),
        doctypePart(
          $,
          "doctype_gap",
          ["doctype_name_eof", "doctype_name_absent"],
          $._named_doctype,
        ),
      ),
    _doctype_separator: ($) =>
      repeat1(choice($._space, issue($, "decode_error"))),
    _doctype_failure: ($) =>
      seq(
        optional($._space),
        issue($, "decode_error"),
        optional($._doctype_separator),
      ),
    _named_doctype: ($) =>
      seq(
        choice(
          field("name", alias($._doctype_name, $.doctype_name)),
          seq($._undecided_doctype, field("name", $.doctype_name)),
          markedIssue($, "invalid_doctype"),
          issue($, "doctype_name_prefix"),
        ),
        optional($._doctype_separator),
        optional($._external_declaration),
      ),
    doctype_name: ($) => splitLexeme($, textFragments($, "doctype_name_text")),
    doctype_text: ($) => splitLexeme($, textFragments($, "doctype_text_part")),
    _external_declaration: ($) =>
      choice(
        seq(
          alias($._system_keyword, $.doctype_keyword),
          doctypePart($, "id_gap", ["id_missing", "id_eof"], $._system_operand),
        ),
        seq(
          alias($._public_keyword, $.doctype_keyword),
          doctypePart($, "id_gap", ["id_missing", "id_eof"], $._public_operand),
        ),
        seq(
          choice(
            markedIssue($, "doctype_junk"),
            issue($, "doctype_keyword_prefix"),
            seq($._undecided_doctype, $.doctype_text),
          ),
          optional($._doctype_separator),
        ),
      ),
    _public_operand: ($) =>
      seq(
        choice(issue($, "bad_public"), markedIssue($, "doctype_unquoted")),
        optional(choice($._doctype_separator, issue($, "id_gap"))),
        optional($._system_operand),
      ),
    _system_operand: ($) =>
      seq(
        choice(
          seq(
            $._system_value,
            field("system_identifier", $.doctype_identifier),
          ),
          issue($, "bad_system"),
          markedIssue($, "doctype_unquoted"),
        ),
        optional($._doctype_separator),
        optional(
          seq(
            markedIssue($, "doctype_trailing"),
            optional($._doctype_separator),
          ),
        ),
      ),
    ...issueRules(
      "bad_public",
      "invalid_syntax",
      ($) => $.nonconforming_doctype_public_identifier,
    ),
    nonconforming_doctype_public_identifier: ($) =>
      field("public_identifier", $.doctype_identifier),
    ...prefixIssueRules(
      "bad_system",
      ($) => $.nonconforming_doctype_system_identifier,
    ),
    nonconforming_doctype_system_identifier: ($) =>
      field("system_identifier", $.doctype_identifier),
    doctype_identifier: ($) =>
      choice(
        ...quoted(
          $._id_double_text,
          $._id_single_text,
          (text) =>
            choice(
              alias(text, $.doctype_identifier_text),
              ...sourceProblems($),
            ),
          issue($, "id_quote_absent"),
          issue($, "id_quote_eof"),
        ),
      ),
    comment: ($) =>
      seq(
        $._comment_body,
        choice(
          "-->",
          issue($, "comment_abrupt"),
          issue($, "comment_incorrect"),
          issue($, "comment_eof"),
        ),
      ),
    _comment_body: ($) =>
      seq(
        "<!--",
        $._comment_begin,
        optional(alias($._comment_content, $.comment_text)),
        repeat($._comment_next),
      ),
    _comment_next: ($) =>
      seq(
        choice(issue($, "comment_nested"), ...sourceProblems($)),
        $._comment_resume,
        optional(alias($._comment_content, $.comment_text)),
      ),
    processing_instruction: ($) => {
      const end = choice(
        ">",
        seq(optional(issue($, "pi_trailing_question")), "?", ">"),
        issue($, "pi_eof"),
      );
      return seq("<", "?", choice(seq($._pi_body, end), issue($, "pi_eof")));
    },
    processing_target: ($) => splitLexeme($, choice(...characterProblems($))),
    _pi_body: ($) => {
      const data = optional(
        field("data", alias($._pi_data, $.processing_data)),
      );
      return seq(
        field("target", alias(/[A-Za-z_][A-Za-z_0-9-]*/, $.processing_target)),
        choice(seq(optional($._space), $._pi_begin), issue($, "pi_gap")),
        data,
        repeat(seq(choice(...sourceProblems($)), $._pi_begin, data)),
      );
    },
  },
});
