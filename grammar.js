import tags from "./src/tags.json" with { type: "json" };

const optionalTags = tags
  .filter((tag) => tag.kind === "OPTIONAL")
  .map((tag) => tag.name);
const rawTags = tags.filter((tag) =>
  ["RCDATA", "RAWTEXT", "SCRIPT", "PLAIN"].includes(tag.kind),
);
const kinds = [
  "normal",
  "table",
  "template",
  "frameset",
  "heading",
  "table_form",
  "void",
  "svg",
  "math",
  "html_integration",
  "math_text",
  "annotation",
  "head_noscript",
  ...optionalTags,
  ...rawTags.map((t) => t.name),
];
const foreignKinds = [
  "svg",
  "math",
  "html_integration",
  "math_text",
  "annotation",
];
const impliedKinds = ["html", "head", "body", "tbody", "colgroup", "tr"];
const digits = Array.from({ length: 4 }, (_, index) => index);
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

const problems = {
  frameset_text: ["invalid_syntax", "misplaced_frameset_text", "text"],
  pi_name_absent: ["invalid_syntax", "missing_processing_target"],
  pi_target_eof: ["incomplete_syntax", "missing_processing_target"],
  control_source: ["invalid_syntax", "control_character_in_input_stream"],
  noncharacter_source: ["invalid_syntax", "noncharacter_in_input_stream"],
  loose_solidus: ["invalid_syntax", "unexpected_solidus_in_tag", "solidus"],
  unfinished_open: ["incomplete_syntax", "eof_before_tag_name", "tag_open"],
  invalid_open: [
    "invalid_syntax",
    "invalid_first_character_of_tag_name",
    "tag_open",
  ],
  empty_end_name: ["invalid_syntax", "missing_end_tag_name", "tag_open"],
  bad_end_open: [
    "invalid_syntax",
    "invalid_first_character_of_tag_name",
    "tag_open",
  ],
  invalid_doctype: ["invalid_syntax", "invalid_doctype_name", "doctype_name"],
  doctype_name_prefix: [
    "incomplete_syntax",
    "invalid_doctype_name",
    "doctype_name",
  ],
  doctype_junk: [
    "invalid_syntax",
    "invalid_sequence_after_doctype_name",
    "doctype_text",
  ],
  doctype_keyword_prefix: [
    "incomplete_syntax",
    "invalid_sequence_after_doctype_name",
    "doctype_text",
  ],
  doctype_trailing: [
    "invalid_syntax",
    "unexpected_doctype_content",
    "doctype_text",
  ],
  doctype_unquoted: [
    "invalid_syntax",
    "unquoted_doctype_identifier",
    "doctype_text",
  ],
  id_missing: ["invalid_syntax", "missing_doctype_identifier"],
  id_eof: ["incomplete_syntax", "missing_doctype_identifier"],
  id_gap: ["invalid_syntax", "missing_whitespace_before_doctype_identifier"],
  id_quote_absent: ["invalid_syntax", "missing_doctype_identifier_quote"],
  id_quote_eof: ["incomplete_syntax", "missing_doctype_identifier_quote"],
  missing_row: ["invalid_syntax", "missing_row_start_tag"],
  table_text: ["invalid_syntax", "misplaced_table_text", "text"],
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
    "declaration_open",
  ],
  declaration_prefix: [
    "incomplete_syntax",
    "incorrectly_opened_comment",
    "declaration_open",
  ],
  bogus_cdata: ["invalid_syntax", "cdata_in_html_content", "declaration_open"],
  reserved_pi: [
    "invalid_syntax",
    "disallowed_processing_instruction_target",
    "processing_target",
  ],
  bad_pi: [
    "invalid_syntax",
    "invalid_processing_instruction_target",
    "processing_target",
  ],
  cdata_eof: ["incomplete_syntax", "missing_cdata_close"],
  end_solidus: ["invalid_syntax", "end_tag_with_trailing_solidus", "solidus"],
  doctype_absent: ["invalid_syntax", "missing_doctype"],
  doctype_eof: ["incomplete_syntax", "missing_doctype"],
  comment_eof: ["incomplete_syntax", "missing_comment_close"],
  comment_abrupt: [
    "invalid_syntax",
    "abrupt_closing_of_empty_comment",
    "comment_end",
  ],
  comment_incorrect: [
    "invalid_syntax",
    "incorrectly_closed_comment",
    "comment_end",
  ],
  comment_nested: ["invalid_syntax", "nested_comment", "comment_marker"],
  pi_eof: ["incomplete_syntax", "missing_processing_instruction_close"],
  slash_invalid: [
    "invalid_syntax",
    "non_void_element_trailing_solidus",
    "solidus",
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
  ...numericProblems,
};

function issue($, key) {
  return field("issue", alias($[`_issue_${key}`], $.syntax_issue));
}
const splitLexemes = {
  invalid_doctype: "doctype_name_text",
  doctype_junk: "doctype_text_part",
  doctype_trailing: "doctype_text_part",
  doctype_unquoted: "doctype_text_part",
  bad_pi: "processing_target_text",
};
function problemRules(key, spec) {
  const [outcome, reason, leaf] = spec;
  const result = {
    [`_issue_${key}`]: ($) => alias($[`_outcome_${key}`], $[outcome]),
    [`_outcome_${key}`]: ($) =>
      alias($[leaf ? `_reason_${key}` : `_${key}`], $[reason]),
  };
  if (!leaf) return result;
  const part = splitLexemes[key];
  if (!part)
    return {
      ...result,
      [`_reason_${key}`]: ($) => alias($[`_${key}`], $[leaf]),
    };
  return {
    ...result,
    [`_reason_${key}`]: ($) => alias($[`source_${key}`], $[leaf]),
    [`source_${key}`]: ($) =>
      seq(
        $[`_${key}`],
        optional(
          seq(
            $._fragment_begin,
            repeat1(
              choice(alias($._fragment_text, $[part]), ...sourceProblems($)),
            ),
            $._fragment_end,
          ),
        ),
      ),
  };
}

function reference($, begin) {
  const end = choice(
    ";",
    issue($, "semicolon_eof"),
    issue($, "semicolon_absent"),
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
        ),
      ),
    ),
  );
}

function sourceProblems($) {
  return [
    "decode_error",
    "null_source",
    "control_source",
    "noncharacter_source",
  ].map((key) => issue($, key));
}

// A run without fields prevents inherited field lookups from entering its children.
function contentRun(...nodes) {
  return prec.right(repeat1(choice(...nodes)));
}

function sectionItems($, extra = [], extraIssues = []) {
  return repeat(
    choice(
      contentRun($._misc, ...extra),
      issue($, "empty_end_name"),
      field("issue", alias($._doctype_issue, $.syntax_issue)),
      field("issue", alias($._ignored_issue, $.syntax_issue)),
      field("issue", alias($._stray_issue, $.syntax_issue)),
      ...extraIssues,
    ),
  );
}

function bodyItems($, kind) {
  const foreign = foreignKinds.includes(kind);
  const child =
    (foreign && kind !== "html_integration") || kind === "template"
      ? alias($[`${kind}_element`], $.element)
      : $.element;
  const nodes = [
    child,
    $.comment,
    $.bogus_comment,
    $.processing_instruction,
    $.character_reference,
    $.text,
  ];
  const issues = [
    ...sourceProblems($),
    $._broken_tag,
    field("issue", alias($._doctype_issue, $.syntax_issue)),
    field("issue", alias($._stray_issue, $.syntax_issue)),
  ];
  if (foreign) nodes.push($.cdata_section);
  if (!foreign || kind === "html_integration" || kind === "math_text")
    issues.push(field("issue", alias($._ignored_issue, $.syntax_issue)));
  if (kind === "frameset")
    issues.push(
      issue($, "frameset_text"),
      field("issue", alias($._frameset_issue, $.syntax_issue)),
    );
  if (["table", "tbody", "thead", "tfoot", "tr"].includes(kind)) {
    issues.push(
      issue($, "table_text"),
      field("issue", alias($._misplaced_table_issue, $.syntax_issue)),
    );
    if (kind === "table") nodes.push($.implied_tbody, $.implied_colgroup);
    else if (kind !== "tr") nodes.push($.implied_tr);
  }
  if (kind === "template")
    nodes.push($.implied_tbody, $.implied_colgroup, $.implied_tr);
  return repeat(choice(contentRun(...nodes), ...issues));
}
function attribute($, duplicate, gap) {
  const name = duplicate
    ? field("issue", alias($._duplicate_issue, $.syntax_issue))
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
    endTag
      ? field("issue", alias($[`_end_${form}_issue`], $.syntax_issue))
      : attributeForms[form]($);
  const planned = `${prefix}planned_attributes`;
  function item($, plan, spaced, adjacent) {
    const head = seq(plan, optional($[planned]));
    return choice(
      seq(head, $._attr_separator, node($, spaced)),
      seq(head, node($, adjacent)),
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
        item($, $._plan_plain, "ordinary", "adjacent"),
        item($, $._plan_duplicate, "duplicate", "adjacent_duplicate"),
      ),
  };
}
function valueParts($, text) {
  return choice(
    contentRun(
      alias(text, $.attribute_text),
      alias($.attribute_reference, $.character_reference),
      alias("&", $.attribute_text),
    ),
    ...sourceProblems($),
  );
}

function startTag($, kind, close, completeOnly = false) {
  const start = seq(
    $[`_kind_${kind}`],
    $._start_markup,
    completeOnly ? close : choice(close, issue($, "tag_eof")),
  );
  return kind === "void"
    ? choice(start, seq($._image_start_markup, close))
    : start;
}

function trailing($) {
  return seq(
    repeat(
      choice(
        contentRun($._misc, alias($.late_noframes, $.element)),
        field("issue", alias($._doctype_issue, $.syntax_issue)),
      ),
    ),
    optional(
      seq(
        field("issue", alias($._trailing_issue, $.syntax_issue)),
        bodyItems($, "body"),
      ),
    ),
  );
}
function contents($, kind, open) {
  if (kind === "html") return seq(open, $._document_sections, $._html_tail);
  if (kind === "void" || kind === "table_form")
    return seq(open, $._empty_boundary);

  let stop = $._boundary;
  if (optionalTags.includes(kind)) stop = $[`_boundary_${kind}`];
  else if (kind === "heading") stop = $._heading_boundary;
  else if (kind === "head_noscript") stop = $._head_noscript_boundary;
  else if (["svg", "math", "annotation"].includes(kind))
    stop = $._foreign_boundary;

  const raw = rawTags.find((tag) => tag.name === kind);
  let items;
  if (raw) {
    items = repeat(
      choice(
        contentRun(
          alias($[`_body_${kind}`], $.text),
          ...(raw.kind === "RCDATA"
            ? [$.character_reference, alias("&", $.text)]
            : []),
        ),
        ...sourceProblems($),
      ),
    );
  } else if (["head", "head_noscript", "colgroup"].includes(kind)) {
    items = sectionItems($, [
      kind === "head" ? alias($.head_element, $.element) : $.element,
    ]);
  } else {
    items = bodyItems($, kind);
  }
  return seq(open, items, stop);
}

function elementBody($, kind) {
  const open = field("start_tag", alias($[`start_${kind}`], $.start_tag));
  const full = contents($, kind, open);
  return foreignKinds.includes(kind)
    ? choice(
        full,
        seq(
          field("start_tag", alias($[`self_${kind}`], $.start_tag)),
          $._empty_boundary,
        ),
      )
    : full;
}

function element($, begin) {
  return seq(begin, $._scoped, $._element_end);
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
    $._slash_gt,
    $._missing_end,
    $._unfinished_element,
    $._begin_html,
    $._begin_svg,
    $._begin_math,
    $._begin_math_text,
    $._begin_annotation,
    $._begin_head,
    $._begin_template,
    $._after_head_element,
    $._head_noscript_boundary,
    $._unfinished_solidus,
    $._boundary,
    $._empty_boundary,
    $._finished,
    $._matched_end,
    $._foreign_boundary,
    $._stray_end,
    $._ignored_start,
    ...["html", "head", "body"].map((kind) => $[`_explicit_begin_${kind}`]),
    ...impliedKinds.map((kind) => $[`_imply_${kind}`]),
    ...impliedKinds.map((kind) => $[`_implied_kind_${kind}`]),
    $._comment_begin,
    $._comment_resume,
    $._comment_content,
    $._comment_end,
    $._pi_begin,
    $._pi_data,
    $._pi_short_end,
    $._pi_long_end,
    $._bogus_eof,
    $._bare_begin,
    $._doctype_name,
    $._doctype_extension,
    $._second_id,
    $._id_no_gap,
    $._public_value,
    $._system_value,
    $._bad_public_value,
    $._bad_system_value,
    $._system_keyword,
    $._public_keyword,
    $._id_double_text,
    $._id_single_text,
    $._bogus_text,
    $._pi_resume,
    $._doctype_no_gap,
    $._after_text,
    $._data_text,
    $._double_text,
    $._single_text,
    $._bare_text,
    $._attr_full_name,
    $._duplicate_name_eof,
    $._attr_parts,
    $._attr_name_text,
    $._attr_name_end,
    $._tag_full_name,
    $._tag_parts,
    $._tag_name_text,
    $._tag_name_end,
    $._fragment_begin,
    $._fragment_text,
    $._fragment_end,
    $._bogus_pi,
    $._cdata_open,
    $._cdata_begin,
    $._cdata_text,
    $._cdata_end,
    $._heading_boundary,
    $._frameset_reference,
    $._frameset_amp,
    $._after_frameset_noframes,
    $._table_reference,
    $._table_amp,
    $._table_element,
    $._data_reference,
    $._literal_amp,
    $._attr_reference,
    $._space_reference,
    $._ref_name,
    $._ref_digits,
    ...Object.keys(problems).map((key) => $[`_${key}`]),
    ...digits.map((digit) => $[`_save_${digit}`]),
    ...digits.map((digit) => $[`_restore_${digit}`]),
    ...digits.map((i) => $[`_push_${i}`]),
    ...digits.map((i) => $[`_pop_${i}`]),
    $._kind_image,
    ...kinds.map((kind) => $[`_kind_${kind}`]),
    ...optionalTags.map((name) => $[`_boundary_${name}`]),
    ...rawTags.map((tag) => $[`_body_${tag.name}`]),
  ],
  rules: {
    document: ($) =>
      seq(
        repeat(choice(contentRun($._misc), issue($, "empty_end_name"))),
        choice($.doctype, issue($, "doctype_absent"), issue($, "doctype_eof")),
        sectionItems($),
        field(
          "document_element",
          choice(alias($.explicit_html, $.element), $.implied_html),
        ),
        trailing($),
      ),
    _element_end: ($) =>
      choice(
        field("end_tag", $.end_tag),
        $._finished,
        field("issue", alias($._missing_end_issue, $.syntax_issue)),
        field("issue", alias($._unfinished_element_issue, $.syntax_issue)),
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
        sectionItems(
          $,
          [],
          [field("issue", alias($._after_head_issue, $.syntax_issue))],
        ),
        choice(
          field("body", $.implied_body),
          seq(
            optional($.implied_body),
            field("body", alias($.explicit_body, $.element)),
          ),
        ),
      ),
    _after_head_issue: ($) => alias($._after_head_invalid, $.invalid_syntax),
    _after_head_invalid: ($) => $.misplaced_head_content,
    misplaced_head_content: ($) => alias($.late_head_element, $.element),
    late_head_element: ($) => element($, $._after_head_element),
    _html_tail: ($) => seq(trailing($), $._boundary_html),
    _misc: ($) =>
      choice(
        alias($._space, $.text),
        alias($.whitespace_reference, $.character_reference),
        $.comment,
        $.bogus_comment,
        $.processing_instruction,
      ),
    ...Object.fromEntries(
      ["html", "head", "body"].map((kind) => [
        `explicit_${kind}`,
        ($) => element($, $[`_explicit_begin_${kind}`]),
      ]),
    ),
    ...Object.fromEntries(
      impliedKinds.map((kind) => [
        `implied_${kind}`,
        ($) => element($, $[`_imply_${kind}`]),
      ]),
    ),

    _doctype_issue: ($) => alias($._doctype_invalid, $.invalid_syntax),
    _doctype_invalid: ($) => $.misplaced_doctype,
    misplaced_doctype: ($) => $.doctype,
    _trailing_issue: ($) => alias($._trailing_invalid, $.invalid_syntax),
    _trailing_invalid: ($) => $.content_after_body,
    content_after_body: ($) =>
      choice(
        field("issue", alias($._ignored_issue, $.syntax_issue)),
        alias($._after_text, $.text),
        alias("&", $.text),
        $._broken_tag,
        $.character_reference,
        $.element,
        alias($.unmatched_tag, $.end_tag),
        ...sourceProblems($),
      ),
    late_noframes: ($) => element($, $._after_frameset_noframes),
    _frameset_issue: ($) => alias($._frameset_invalid, $.invalid_syntax),
    _frameset_invalid: ($) =>
      alias($._frameset_characters, $.misplaced_frameset_text),
    _frameset_characters: ($) =>
      choice(
        alias($.frameset_char_ref, $.character_reference),
        seq($._frameset_amp, alias("&", $.text)),
      ),
    frameset_char_ref: ($) => reference($, $._frameset_reference),
    _misplaced_table_issue: ($) =>
      alias($._misplaced_table_invalid, $.invalid_syntax),
    _misplaced_table_invalid: ($) =>
      choice(
        alias($._misplaced_table_text, $.misplaced_table_text),
        $.misplaced_table_element,
      ),
    _misplaced_table_text: ($) =>
      choice(
        alias($.table_char_ref, $.character_reference),
        seq($._table_amp, alias("&", $.text)),
      ),
    table_char_ref: ($) => reference($, $._table_reference),
    misplaced_table_element: ($) => alias($.table_child, $.element),
    table_child: ($) => element($, $._table_element),
    head_element: ($) => element($, $._begin_head),
    element: ($) => element($, $._begin_html),
    ...Object.fromEntries(
      ["svg", "math", "math_text", "annotation", "template"].map((kind) => [
        `${kind}_element`,
        ($) => element($, $[`_begin_${kind}`]),
      ]),
    ),
    _scoped: ($) =>
      choice(
        $._matched,
        ...digits.map((digit) =>
          seq($[`_save_${digit}`], $._scoped, $[`_restore_${digit}`]),
        ),
      ),
    _matched: ($) =>
      choice(
        $._contents,
        ...digits.map((i) => seq($[`_push_${i}`], $._matched, $[`_pop_${i}`])),
      ),
    _contents: ($) =>
      choice(
        ...kinds.map((kind) => $[`_content_${kind}`]),
        ...impliedKinds.map((kind) => $[`_content_implied_${kind}`]),
      ),
    ...Object.fromEntries(
      kinds.map((kind) => [`_content_${kind}`, ($) => elementBody($, kind)]),
    ),
    ...Object.fromEntries(
      impliedKinds.map((kind) => [
        `_content_implied_${kind}`,
        ($) =>
          contents(
            $,
            kind,
            kind === "tr"
              ? seq($._implied_kind_tr, issue($, "missing_row"))
              : $[`_implied_kind_${kind}`],
          ),
      ]),
    ),
    ...Object.fromEntries(
      kinds.map((kind) => [
        `start_${kind}`,
        ($) =>
          startTag(
            $,
            kind,
            foreignKinds.includes(kind)
              ? ">"
              : kind === "void"
                ? choice(">", seq("/", ">"))
                : choice(">", seq(issue($, "slash_invalid"), ">")),
          ),
      ]),
    ),
    ...Object.fromEntries(
      foreignKinds.map((kind) => [
        `self_${kind}`,
        ($) => startTag($, kind, alias($._slash_gt, "/>"), true),
      ]),
    ),
    ...Object.fromEntries(
      Object.entries(attributeForms).flatMap(([form, node]) => [
        [
          `_end_${form}_issue`,
          ($) => alias($[`_end_${form}_invalid`], $.invalid_syntax),
        ],
        [
          `_end_${form}_invalid`,
          ($) => alias($[`_end_${form}_attribute`], $.end_tag_with_attributes),
        ],
        [`_end_${form}_attribute`, node],
      ]),
    ),
    _ignored_issue: ($) => alias($._ignored_invalid, $.invalid_syntax),
    _ignored_invalid: ($) => $.unexpected_start_tag,
    unexpected_start_tag: ($) =>
      choice(
        alias($.ignored_markup, $.start_tag),
        alias($.start_void, $.start_tag),
      ),
    ignored_markup: ($) =>
      seq(
        $._ignored_start,
        $._start_markup,
        choice(">", seq(issue($, "slash_invalid"), ">"), issue($, "tag_eof")),
      ),
    _stray_issue: ($) => alias($._stray_invalid, $.invalid_syntax),
    _stray_invalid: ($) => $.unexpected_end_tag,
    unexpected_end_tag: ($) => alias($.unmatched_tag, $.end_tag),
    _start_markup: ($) => seq("<", field("name", $.tag_name), $._attributes),
    _image_start_markup: ($) =>
      seq(
        $._kind_image,
        "<",
        field("name", alias($.image_name, $.tag_name)),
        $._attributes,
      ),
    image_name: ($) => issue($, "image_name"),
    ...problemRules("image_name", [
      "invalid_syntax",
      "unexpected_image_start_tag",
      "tag_name_text",
    ]),
    _image_name: ($) => $._tag_full_name,
    _end_markup: ($) =>
      seq("</", field("name", $.tag_name), $._end_attributes, $._end_delimiter),
    _end_delimiter: ($) =>
      choice(">", seq(issue($, "end_solidus"), ">"), issue($, "tag_eof")),
    unmatched_tag: ($) => seq($._stray_end, $._end_markup),
    end_tag: ($) => seq($._matched_end, $._end_markup),
    cdata_section: ($) =>
      seq(
        alias($._cdata_open, "<![CDATA["),
        $._cdata_begin,
        optional(alias($._cdata_text, $.cdata_text)),
        repeat(
          seq(
            choice(...sourceProblems($)),
            $._cdata_begin,
            optional(alias($._cdata_text, $.cdata_text)),
          ),
        ),
        choice(alias($._cdata_end, "]]>"), issue($, "cdata_eof")),
      ),
    bogus_comment: ($) =>
      seq(
        choice(
          issue($, "bogus_declaration"),
          issue($, "declaration_prefix"),
          issue($, "bad_end_open"),
          issue($, "bogus_cdata"),
          seq(
            alias($._bogus_pi, "<?"),
            choice(
              issue($, "bad_pi"),
              issue($, "reserved_pi"),
              issue($, "pi_name_absent"),
            ),
          ),
        ),
        repeat(
          choice(alias($._bogus_text, $.comment_text), ...sourceProblems($)),
        ),
        choice(">", $._bogus_eof),
      ),
    tag_name: ($) =>
      choice(
        $._tag_full_name,
        seq(
          $._tag_parts,
          repeat1(
            choice(
              alias($._tag_name_text, $.tag_name_text),
              ...sourceProblems($),
            ),
          ),
          $._tag_name_end,
        ),
      ),
    _space: () => token(repeat1(choice(" ", "\t", "\n", "\f", "\r"))),
    ...attributeListRules(false),
    ...attributeListRules(true),
    _attr_separator: ($) =>
      repeat1(
        choice(
          $._space,
          issue($, "loose_solidus"),
          alias($._unfinished_solidus, $.solidus),
        ),
      ),
    attribute: ($) => attribute($, false, false),
    duplicate_attr: ($) => attribute($, true, false),
    adjacent_attr: ($) => attribute($, false, true),
    adjacent_duplicate: ($) => attribute($, true, true),
    _duplicate_issue: ($) =>
      choice(
        alias($._duplicate_invalid, $.invalid_syntax),
        alias($._duplicate_incomplete, $.incomplete_syntax),
      ),
    _duplicate_invalid: ($) => $.duplicate_attribute,
    _duplicate_incomplete: ($) =>
      seq($._duplicate_name_eof, $.duplicate_attribute),
    duplicate_attribute: ($) => $.attribute_name,
    _missing_end_issue: ($) => alias($._missing_invalid, $.invalid_syntax),
    _missing_invalid: ($) => alias($._missing_end, $.missing_end_tag),
    _unfinished_element_issue: ($) =>
      alias($._missing_incomplete, $.incomplete_syntax),
    _missing_incomplete: ($) => alias($._unfinished_element, $.missing_end_tag),
    attribute_name: ($) =>
      choice(
        $._attr_full_name,
        seq(
          $._attr_parts,
          repeat1(
            choice(
              alias($._attr_name_text, $.attribute_name_text),
              issue($, "attr_equals"),
              issue($, "attr_invalid"),
              ...sourceProblems($),
            ),
          ),
          $._attr_name_end,
        ),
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
        seq(
          '"',
          repeat(valueParts($, $._double_text)),
          choice('"', issue($, "quote_eof")),
        ),
        seq(
          "'",
          repeat(valueParts($, $._single_text)),
          choice("'", issue($, "quote_eof")),
        ),
        seq(
          $._bare_begin,
          repeat1(
            choice(valueParts($, $._bare_text), issue($, "bare_invalid")),
          ),
        ),
      ),
    character_reference: ($) => reference($, $._data_reference),
    whitespace_reference: ($) => reference($, $._space_reference),
    attribute_reference: ($) => reference($, $._attr_reference),
    ...Object.assign(
      {},
      ...Object.entries(problems).map(([key, spec]) => problemRules(key, spec)),
    ),
    text: ($) => choice($._data_text, seq($._literal_amp, "&")),
    _broken_tag: ($) =>
      choice(
        issue($, "unfinished_open"),
        issue($, "invalid_open"),
        issue($, "empty_end_name"),
      ),
    doctype: ($) =>
      seq($._doctype_head, optional($._external_declaration), $._doctype_final),
    _doctype_final: ($) =>
      seq(
        optional($._space),
        optional(issue($, "doctype_trailing")),
        choice(">", issue($, "tag_eof")),
      ),
    _doctype_head: ($) =>
      seq(
        alias(/<!doctype/i, "<!DOCTYPE"),
        choice($._space, issue($, "doctype_gap"), $._doctype_no_gap),
        choice(
          field("name", alias($._doctype_name, $.doctype_name)),
          issue($, "invalid_doctype"),
          issue($, "doctype_name_prefix"),
          issue($, "doctype_name_eof"),
          issue($, "doctype_name_absent"),
        ),
      ),
    _external_declaration: ($) =>
      seq(
        $._doctype_extension,
        $._space,
        choice(
          seq(
            alias($._system_keyword, $.doctype_keyword),
            $._id_space,
            $._system_operand,
          ),
          seq(
            alias($._public_keyword, $.doctype_keyword),
            $._id_space,
            $._public_operand,
            optional(seq($._second_id, $._id_space, $._system_operand)),
          ),
          issue($, "doctype_junk"),
          issue($, "doctype_keyword_prefix"),
        ),
      ),
    _id_space: ($) => choice($._space, issue($, "id_gap"), $._id_no_gap),
    ...Object.fromEntries(
      ["public", "system"].flatMap((kind) => [
        [
          `_${kind}_operand`,
          ($) =>
            choice(
              seq(
                $[`_${kind}_value`],
                field(`${kind}_identifier`, $.doctype_identifier),
              ),
              field("issue", alias($[`_bad_${kind}_issue`], $.syntax_issue)),
              issue($, "id_missing"),
              issue($, "id_eof"),
              issue($, "doctype_unquoted"),
            ),
        ],
        [
          `_bad_${kind}_issue`,
          ($) => alias($[`_bad_${kind}_outcome`], $.invalid_syntax),
        ],
        [
          `_bad_${kind}_outcome`,
          ($) => $[`nonconforming_doctype_${kind}_identifier`],
        ],
        [
          `nonconforming_doctype_${kind}_identifier`,
          ($) =>
            seq(
              $[`_bad_${kind}_value`],
              field(`${kind}_identifier`, $.doctype_identifier),
            ),
        ],
      ]),
    ),
    doctype_identifier: ($) =>
      choice(
        ...[
          ['"', $._id_double_text],
          ["'", $._id_single_text],
        ].map(([quote, body]) =>
          seq(
            quote,
            repeat(
              choice(
                alias(body, $.doctype_identifier_text),
                ...sourceProblems($),
              ),
            ),
            choice(
              quote,
              issue($, "id_quote_absent"),
              issue($, "id_quote_eof"),
            ),
          ),
        ),
      ),
    comment: ($) =>
      seq(
        "<!--",
        $._comment_begin,
        optional(alias($._comment_content, $.comment_text)),
        repeat($._comment_next),
        $._comment_close,
      ),
    _comment_next: ($) =>
      seq(
        choice(issue($, "comment_nested"), ...sourceProblems($)),
        $._comment_resume,
        optional(alias($._comment_content, $.comment_text)),
      ),
    _comment_close: ($) =>
      choice(
        alias($._comment_end, "-->"),
        issue($, "comment_abrupt"),
        issue($, "comment_incorrect"),
        issue($, "comment_eof"),
      ),
    processing_instruction: ($) =>
      choice(
        seq($._pi_head, $._pi_segments),
        seq("<?", issue($, "pi_target_eof"), issue($, "pi_eof")),
      ),
    _pi_head: ($) =>
      seq(
        "<?",
        field("target", alias(/[A-Za-z_][A-Za-z_0-9-]*/, $.processing_target)),
        optional($._space),
        $._pi_begin,
      ),
    _pi_segments: ($) =>
      seq(
        optional(field("data", alias($._pi_data, $.processing_data))),
        repeat(
          seq(
            choice(...sourceProblems($)),
            $._pi_resume,
            optional(field("data", alias($._pi_data, $.processing_data))),
          ),
        ),
        choice(
          alias($._pi_short_end, ">"),
          alias($._pi_long_end, "?>"),
          issue($, "pi_eof"),
        ),
      ),
  },
});
