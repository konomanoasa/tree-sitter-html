import tags from "./src/tags.json" with { type: "json" };

const optionalTags = tags
  .filter((tag) => tag.kind === "OPTIONAL")
  .map((tag) => tag.name);
const rawTags = tags.filter((tag) =>
  ["RCDATA", "RAWTEXT", "SCRIPT", "PLAIN"].includes(tag.kind),
);
const foreignKinds = [
  "svg",
  "math",
  "html_integration",
  "math_text",
  "annotation",
];
const kinds = [
  "normal",
  "table",
  "template",
  "frameset",
  "heading",
  "anchor",
  "table_form",
  "form",
  "void",
  ...foreignKinds,
  "head_noscript",
  ...optionalTags,
  ...rawTags.map((t) => t.name),
];
const impliedKinds = ["html", "head", "body", "tbody", "colgroup", "tr"];
const nestedKinds = kinds.filter((kind) => kind !== "html");
const nestedImpliedKinds = impliedKinds.filter((kind) => kind !== "html");
const digits = Array.from({ length: 4 }, (_, index) => index);
const scopeDigits = [...digits, 4, 5, 6];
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
  resumed_start: ["invalid_syntax", "content_after_body", "tag_open"],
  resumed_end: ["invalid_syntax", "content_after_body", "tag_open"],
  resumed_start_eof: ["incomplete_syntax", "content_after_body", "tag_open"],
  resumed_end_eof: ["incomplete_syntax", "content_after_body", "tag_open"],
  select_name: [
    "invalid_syntax",
    "misplaced_select_start_tag",
    "tag_name_text",
  ],
  select_name_eof: [
    "incomplete_syntax",
    "misplaced_select_start_tag",
    "tag_name_text",
  ],
  ruby_name: ["invalid_syntax", "misplaced_ruby_start_tag", "tag_name_text"],
  ruby_name_eof: [
    "incomplete_syntax",
    "misplaced_ruby_start_tag",
    "tag_name_text",
  ],
  heading_name: ["invalid_syntax", "mismatched_end_tag_name", "tag_name_text"],
  heading_name_eof: [
    "incomplete_syntax",
    "mismatched_end_tag_name",
    "tag_name_text",
  ],
  frameset_text: ["invalid_syntax", "misplaced_frameset_text", "text"],
  first_bad_pi: [
    "invalid_syntax",
    "invalid_first_character_of_processing_instruction_target",
    "processing_target",
  ],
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
  missing_row_prefix: ["incomplete_syntax", "missing_row_start_tag"],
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
  script_eof: ["incomplete_syntax", "eof_in_script_html_comment_like_text"],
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
  pi_eof: ["incomplete_syntax", "eof_in_processing_instruction"],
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

// An issue nests syntax_issue, its outcome and its reason over one range.
function issue($, name) {
  return field("issue", alias($[`_${name}_issue`], $.syntax_issue));
}
function issueRules(name, outcome, reason) {
  return {
    [`_${name}_issue`]: ($) => alias($[`_${name}_outcome`], $[outcome]),
    [`_${name}_outcome`]: reason,
  };
}
function tagIssueRules(name, reason, prefixReason = reason) {
  return {
    [`_${name}_outcome`]: reason,
    [`_${name}_issue`]: ($) =>
      choice(
        alias($[`_${name}_outcome`], $.invalid_syntax),
        alias($[`_${name}_unfinished`], $.incomplete_syntax),
      ),
    [`_${name}_unfinished`]: ($) => seq($[`_${name}_prefix`], prefixReason($)),
  };
}
const splitLexemes = {
  invalid_doctype: "doctype_name_text",
  doctype_junk: "doctype_text_part",
  doctype_trailing: "doctype_text_part",
  doctype_unquoted: "doctype_text_part",
  first_bad_pi: "processing_target_text",
  bad_pi: "processing_target_text",
};
function problemRules(key, spec) {
  const [outcome, reason, leaf] = spec;
  const result = issueRules(key, outcome, ($) =>
    alias($[leaf ? `_${key}_reason` : `_${key}`], $[reason]),
  );
  if (!leaf) return result;
  const part = splitLexemes[key];
  if (!part)
    return {
      ...result,
      [`_${key}_reason`]: ($) => alias($[`_${key}`], $[leaf]),
    };
  return {
    ...result,
    [`_${key}_reason`]: ($) => alias($[`source_${key}`], $[leaf]),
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

function characterProblems($) {
  return ["null_source", "control_source", "noncharacter_source"].map((key) =>
    issue($, key),
  );
}

function sourceProblems($) {
  return [issue($, "decode_error"), ...characterProblems($)];
}

// Characters that the table and frameset rules ignore one at a time.
function misplacedCharacters($, reference, amp) {
  return choice(
    alias(reference, $.character_reference),
    seq(amp, alias("&", $.text)),
    $._misplaced_input,
  );
}

// A run without fields prevents inherited field lookups from entering its children.
function contentRun(...nodes) {
  return prec.right(repeat1(choice(...nodes)));
}

function sectionItems($, extra = [], extraIssues = []) {
  return trailingItems($, extra, [issue($, "stray"), ...extraIssues]);
}

// Items that the after body and after frameset rules keep in their mode.
function trailingItems($, extra = [], extraIssues = []) {
  return repeat(
    choice(
      contentRun($._misc, ...extra),
      issue($, "decode_error"),
      issue($, "doctype"),
      issue($, "empty_end_name"),
      issue($, "ignored"),
      ...extraIssues,
    ),
  );
}

function bodyItems($, kind, planning = true) {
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
    issue($, "doctype"),
    issue($, "stray"),
  ];
  if (kind !== "frameset") {
    nodes.push(alias($.reconstructed_end_tag, $.end_tag));
    issues.push($._nested_document_end, issue($, "nested_element"));
  }
  if (foreign) nodes.push($.cdata_section);
  if (!foreign || kind === "html_integration" || kind === "math_text")
    issues.push(issue($, "ignored"));
  if (kind === "frameset")
    issues.push(
      issue($, "frameset_text"),
      issue($, "frameset"),
      issue($, "frameset_space_prefix"),
    );
  if (["table", "tbody", "thead", "tfoot", "tr", "template"].includes(kind)) {
    issues.push($._table_characters, issue($, "misplaced_table"));
    if (kind === "template") {
      issues.push(issue($, "table_text"), issue($, "table_space_prefix"));
      nodes.push($.implied_tbody, $.implied_colgroup, $.implied_tr);
    } else if (kind === "table")
      nodes.push($.implied_tbody, $.implied_colgroup);
    else if (kind !== "tr") nodes.push($.implied_tr);
  }
  if (
    planning &&
    !foreign &&
    !["table", "tbody", "thead", "tfoot", "tr", "frameset"].includes(kind)
  )
    return repeat(
      choice(
        contentRun(...nodes),
        ...issues,
        $[
          kind === "template"
            ? "_planned_template_items"
            : "_planned_normal_items"
        ],
      ),
    );
  return repeat(choice(contentRun(...nodes), ...issues));
}
function formattingSequence(kind) {
  const sequence = `_format_sequence_${kind}`;
  return {
    [`_planned_${kind}_items`]: ($) => seq($._format_plan, $[sequence]),
    [sequence]: ($) =>
      choice(
        seq(
          $._format_ready,
          contentRun(
            kind === "template"
              ? alias($.template_element, $.element)
              : $.element,
          ),
        ),
        ...["accepted", "crossing", "stray", "reprocess"].map((result) =>
          seq(
            $[`_hint_${result}`],
            $[sequence],
            bodyItems($, kind, false),
            $[`_use_${result}`],
            ...(result === "reprocess"
              ? []
              : [
                  result === "accepted"
                    ? alias($.reconstructed_end_tag, $.end_tag)
                    : issue(
                        $,
                        result === "crossing" ? "nested_element" : "stray",
                      ),
                ]),
          ),
        ),
      ),
  };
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

function contents($, kind, open) {
  if (kind === "void" || kind === "table_form")
    return seq(open, $._empty_boundary);

  let stop = $._boundary;
  if (optionalTags.includes(kind)) stop = $[`_boundary_${kind}`];
  else if (kind === "script")
    stop = seq(optional(issue($, "script_eof")), stop);
  else if (kind === "form") stop = $._form_boundary;
  else if (kind === "anchor") stop = $._anchor_boundary;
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
  // A later replacement frameset determines whether html extends past its end tag.
  conflicts: ($) => [[$._element_end, $._body_section]],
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
    $._mismatched_heading_end,
    $._foreign_boundary,
    $._stray_end,
    $._form_boundary,
    $._push_form_scope,
    $._pop_form_scope,
    $._nested_element,
    $._reconstructed_end,
    $._format_plan,
    $._format_ready,
    $._hint_accepted,
    $._hint_crossing,
    $._hint_stray,
    $._hint_reprocess,
    $._use_accepted,
    $._use_crossing,
    $._use_stray,
    $._use_reprocess,
    $._nested_element_prefix,
    $._nested_section_prefix,
    $._nested_section,
    $._misnested_section,
    $._tail_end,
    $._resume_at_tag,
    $._tail_html,
    $._ignored_start,
    $._ignored_prefix,
    $._stray_prefix,
    $._misplaced_table_prefix,
    $._after_head_prefix,
    $._trailing_prefix,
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
    $._initial_doctype_open,
    $._doctype_name,
    $._doctype_extension,
    $._second_id,
    $._id_no_gap,
    $._system_value,
    $._bad_system_prefix,
    $._system_keyword,
    $._public_keyword,
    $._id_double_text,
    $._id_single_text,
    $._bogus_text,
    $._pi_resume,
    $._doctype_no_gap,
    $._after_body,
    $._possible_late_frameset,
    $._after_frameset,
    $._trailing_start,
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
    $._bogus_pi_target,
    $._cdata_open,
    $._cdata_begin,
    $._cdata_text,
    $._cdata_end,
    $._heading_boundary,
    $._anchor_boundary,
    $._frameset_reference,
    $._frameset_amp,
    $._after_frameset_noframes,
    $._table_blank_run,
    $._table_mixed_run,
    $._table_prefix_run,
    $._table_run_end,
    $._table_reference,
    $._space_prefix_reference,
    $._space_prefix_text,
    $._table_amp,
    $._misplaced_source,
    $._table_element,
    $._data_reference,
    $._literal_amp,
    $._attr_reference,
    $._space_reference,
    $._ref_name,
    $._ref_digits,
    ...Object.keys(problems).map((key) => $[`_${key}`]),
    ...scopeDigits.map((digit) => $[`_save_${digit}`]),
    ...scopeDigits.map((digit) => $[`_restore_${digit}`]),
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
        repeat(
          choice(
            contentRun($._misc),
            issue($, "decode_error"),
            issue($, "empty_end_name"),
          ),
        ),
        choice(
          alias($.initial_doctype, $.doctype),
          issue($, "doctype_absent"),
          issue($, "doctype_eof"),
        ),
        sectionItems($),
        field(
          "document_element",
          choice(alias($.explicit_html, $.element), $.implied_html),
        ),
        choice($._trailing, $._late_frameset_tail),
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
    _body_section: ($) => {
      const body = field("body", alias($.explicit_body, $.element));
      const end = seq($._boundary_html, $._element_end);
      const tail = seq($._body_tail, optional($._resumed_body));
      return seq(
        sectionItems($, [], [issue($, "after_head")]),
        choice(
          seq(field("body", $.implied_body), tail, end),
          seq(body, $._trailing, end),
          seq($.implied_body, optional(tail), body, $._frameset_tail, end),
          prec.dynamic(
            1,
            seq(
              $.implied_body,
              tail,
              $._boundary_html,
              field("end_tag", $.end_tag),
              $._late_frameset_tail,
              body,
            ),
          ),
        ),
      );
    },
    ...tagIssueRules("after_head", ($) => $.misplaced_head_content),
    misplaced_head_content: ($) => alias($.late_head_element, $.element),
    late_head_element: ($) => element($, $._after_head_element),
    _trailing: ($) =>
      choice(seq($._body_tail, optional($._resumed_body)), $._frameset_tail),
    // Resumed content follows the tail rather than ending it, so that after a
    // reused tail the scanner still sees whether body content has resumed.
    _body_tail: ($) => seq($._after_body, trailingItems($)),
    _late_frameset_tail: ($) =>
      seq(
        $._possible_late_frameset,
        trailingItems($),
        optional($._resumed_body),
      ),
    _resumed_body: ($) =>
      seq(
        choice(
          issue($, "trailing"),
          seq(issue($, "trailing_section"), $._nested_document_tail),
        ),
        bodyItems($, "body"),
      ),
    _frameset_tail: ($) =>
      seq(
        $._after_frameset,
        trailingItems(
          $,
          [
            alias($.late_noframes, $.element),
            alias($.tail_html_tag, $.end_tag),
          ],
          [issue($, "frameset_trailing")],
        ),
      ),
    _misc: ($) =>
      choice(
        alias($._space, $.text),
        alias($.whitespace_reference, $.character_reference),
        $.comment,
        $.bogus_comment,
        $.processing_instruction,
      ),
    explicit_html: ($) =>
      seq(
        $._explicit_begin_html,
        field("start_tag", alias($.start_html, $.start_tag)),
        $._document_sections,
      ),
    implied_html: ($) =>
      seq($._imply_html, $._implied_kind_html, $._document_sections),
    ...Object.fromEntries(
      ["head", "body"].map((kind) => [
        `explicit_${kind}`,
        ($) => element($, $[`_explicit_begin_${kind}`]),
      ]),
    ),
    ...Object.fromEntries(
      nestedImpliedKinds.map((kind) => [
        `implied_${kind}`,
        ($) => element($, $[`_imply_${kind}`]),
      ]),
    ),

    ...issueRules("doctype", "invalid_syntax", ($) => $.misplaced_doctype),
    misplaced_doctype: ($) => $.doctype,
    ...tagIssueRules("trailing", ($) => $.content_after_body),
    ...issueRules("trailing_section", "invalid_syntax", ($) =>
      alias($.trailing_section, $.content_after_body),
    ),
    trailing_section: ($) => alias($.nested_section_tag, $.end_tag),
    content_after_body: ($) =>
      choice(
        $._trailing_data,
        seq($._trailing_start, issue($, "ignored")),
        $.element,
        issue($, "stray"),
      ),
    ...tagIssueRules("frameset_trailing", ($) =>
      alias($._ignored_after_frameset, $.content_after_body),
    ),
    _frameset_trailing_prefix: ($) => $._trailing_prefix,
    _ignored_after_frameset: ($) =>
      choice(
        $._trailing_data,
        seq($._trailing_start, $._ignored_start_tag),
        alias($.unmatched_tag, $.end_tag),
      ),
    _trailing_data: ($) =>
      choice(
        alias($._after_text, $.text),
        seq($._literal_amp, alias("&", $.text)),
        issue($, "unfinished_open"),
        issue($, "invalid_open"),
        $.character_reference,
        ...characterProblems($),
      ),
    late_noframes: ($) => element($, $._after_frameset_noframes),
    ...issueRules("frameset", "invalid_syntax", ($) =>
      alias($._frameset_characters, $.misplaced_frameset_text),
    ),
    _frameset_characters: ($) =>
      misplacedCharacters($, $.frameset_char_ref, $._frameset_amp),
    frameset_char_ref: ($) => reference($, $._frameset_reference),
    ...tagIssueRules(
      "misplaced_table",
      ($) =>
        choice(
          alias($._misplaced_table_text, $.misplaced_table_text),
          $.misplaced_table_element,
        ),
      ($) => $.misplaced_table_element,
    ),
    _table_characters: ($) => {
      const run = (start, ...items) =>
        seq(
          start,
          repeat(
            choice(
              issue($, "decode_error"),
              issue($, "null_source"),
              issue($, "empty_end_name"),
              ...items,
            ),
          ),
          $._table_run_end,
        );
      return choice(
        run($._table_blank_run, contentRun($.text, $.character_reference)),
        run(
          $._table_mixed_run,
          issue($, "table_text"),
          issue($, "buffered_table"),
          issue($, "table_open_prefix"),
        ),
        run(
          $._table_prefix_run,
          issue($, "table_space_prefix"),
          issue($, "table_open_prefix"),
        ),
      );
    },
    ...issueRules("table_open_prefix", "incomplete_syntax", ($) =>
      alias($._buffered_open_prefix, $.misplaced_table_text),
    ),
    _buffered_open_prefix: ($) => issue($, "unfinished_open"),
    ...issueRules("buffered_table", "invalid_syntax", ($) =>
      alias($._buffered_table_item, $.misplaced_table_text),
    ),
    _buffered_table_item: ($) =>
      choice($._misplaced_table_text, issue($, "invalid_open")),
    _misplaced_table_text: ($) =>
      misplacedCharacters($, $.table_char_ref, $._table_amp),
    table_char_ref: ($) => reference($, $._table_reference),
    _misplaced_input: ($) =>
      seq($._misplaced_source, choice(...characterProblems($))),
    ...issueRules("table_space_prefix", "incomplete_syntax", ($) =>
      alias($._space_prefix, $.misplaced_table_text),
    ),
    ...issueRules("frameset_space_prefix", "incomplete_syntax", ($) =>
      alias($._space_prefix, $.misplaced_frameset_text),
    ),
    _space_prefix: ($) =>
      choice(
        alias($._space_prefix_text, $.text),
        alias($.space_prefix_ref, $.character_reference),
      ),
    space_prefix_ref: ($) => reference($, $._space_prefix_reference),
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
        ...scopeDigits.map((digit) =>
          seq($[`_save_${digit}`], $._scoped, $[`_restore_${digit}`]),
        ),
      ),
    _matched: ($) =>
      choice(
        $._contents,
        seq($._push_form_scope, $._matched, $._pop_form_scope),
        ...digits.map((i) => seq($[`_push_${i}`], $._matched, $[`_pop_${i}`])),
      ),
    _contents: ($) =>
      choice(
        ...nestedKinds.map((kind) => $[`_content_${kind}`]),
        ...nestedImpliedKinds.map((kind) => $[`_content_implied_${kind}`]),
      ),
    ...Object.fromEntries(
      nestedKinds.map((kind) => [
        `_content_${kind}`,
        ($) => elementBody($, kind),
      ]),
    ),
    ...Object.fromEntries(
      nestedImpliedKinds.map((kind) => [
        `_content_implied_${kind}`,
        ($) =>
          contents(
            $,
            kind,
            kind === "tr"
              ? seq(
                  $._implied_kind_tr,
                  choice(
                    issue($, "missing_row"),
                    issue($, "missing_row_prefix"),
                  ),
                )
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
    ...Object.assign(
      {},
      ...Object.entries(attributeForms).map(([form, node]) => ({
        ...issueRules(`end_${form}`, "invalid_syntax", ($) =>
          alias($[`_end_${form}_attribute`], $.end_tag_with_attributes),
        ),
        [`_end_${form}_attribute`]: node,
      })),
    ),
    ...tagIssueRules("ignored", ($) => $.unexpected_start_tag),
    unexpected_start_tag: ($) => $._ignored_start_tag,
    _ignored_start_tag: ($) =>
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
    ...tagIssueRules("stray", ($) => $.unexpected_end_tag),
    unexpected_end_tag: ($) => alias($.unmatched_tag, $.end_tag),
    _start_open: ($) =>
      choice("<", issue($, "resumed_start"), issue($, "resumed_start_eof")),
    _end_open: ($) =>
      choice("</", issue($, "resumed_end"), issue($, "resumed_end_eof")),
    _start_markup: ($) =>
      seq($._start_open, field("name", $.tag_name), $._attributes),
    _image_start_markup: ($) =>
      seq(
        $._kind_image,
        $._start_open,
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
      seq($._end_open, field("name", $.tag_name), $._end_tail),
    _end_tail: ($) =>
      seq(
        $._end_attributes,
        choice(">", seq(issue($, "end_solidus"), ">"), issue($, "tag_eof")),
      ),
    ...tagIssueRules("nested_element", ($) =>
      alias($.misnested_element_tag, $.misnested_end_tag),
    ),
    misnested_element_tag: ($) => alias($.nested_element_tag, $.end_tag),
    ...formattingSequence("normal"),
    ...formattingSequence("template"),
    reconstructed_end_tag: ($) => seq($._reconstructed_end, $._end_markup),
    nested_element_tag: ($) => seq($._nested_element, $._end_markup),
    ...tagIssueRules("nested_section", ($) =>
      alias($.misnested_section_tag, $.misnested_end_tag),
    ),
    misnested_section_tag: ($) => alias($.invalid_section_tag, $.end_tag),
    invalid_section_tag: ($) => seq($._misnested_section, $._end_markup),
    nested_section_tag: ($) => seq($._nested_section, $._end_markup),
    tail_html_tag: ($) => seq($._tail_html, $._end_markup),
    _nested_document_end: ($) =>
      seq(
        choice(
          alias($.nested_section_tag, $.end_tag),
          issue($, "nested_section"),
        ),
        $._nested_document_tail,
      ),
    _nested_document_tail: ($) =>
      seq(
        trailingItems($, [alias($.tail_html_tag, $.end_tag)]),
        choice($._tail_end, $._resume_at_tag, issue($, "nested_trailing")),
      ),
    _nested_trailing_prefix: ($) => $._trailing_prefix,
    ...tagIssueRules("nested_trailing", ($) =>
      alias($._trailing_data, $.content_after_body),
    ),
    unmatched_tag: ($) => seq($._stray_end, $._end_markup),
    end_tag: ($) =>
      choice(
        seq($._matched_end, $._end_markup),
        seq(
          $._mismatched_heading_end,
          $._end_open,
          field("name", alias($.mismatched_heading_name, $.tag_name)),
          $._end_tail,
        ),
      ),
    mismatched_heading_name: ($) =>
      choice(issue($, "heading_name"), issue($, "heading_name_eof")),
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
      choice(
        seq(alias($._bogus_pi, "<?"), issue($, "pi_first_close")),
        seq(
          choice(
            issue($, "bogus_declaration"),
            issue($, "declaration_prefix"),
            issue($, "bad_end_open"),
            issue($, "bogus_cdata"),
            seq(
              alias($._bogus_pi, "<?"),
              choice(
                issue($, "first_bad_pi"),
                issue($, "reserved_pi"),
                issue($, "decode_error"),
                seq(
                  field(
                    "target",
                    alias($._bogus_pi_target, $.processing_target),
                  ),
                  choice(issue($, "bad_pi"), issue($, "decode_error")),
                ),
              ),
            ),
          ),
          repeat(
            choice(alias($._bogus_text, $.comment_text), ...sourceProblems($)),
          ),
          choice(">", $._bogus_eof),
        ),
      ),
    ...issueRules("pi_first_close", "invalid_syntax", ($) =>
      alias(
        $._pi_close_delimiter,
        $.invalid_first_character_of_processing_instruction_target,
      ),
    ),
    _pi_close_delimiter: ($) => alias(">", $.comment_end),
    tag_name: ($) =>
      choice(
        $._tag_full_name,
        issue($, "select_name"),
        issue($, "select_name_eof"),
        issue($, "ruby_name"),
        issue($, "ruby_name_eof"),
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
    ...issueRules("missing_end", "invalid_syntax", ($) =>
      alias($._missing_end, $.missing_end_tag),
    ),
    ...issueRules("unfinished_element", "incomplete_syntax", ($) =>
      alias($._unfinished_element, $.missing_end_tag),
    ),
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
    initial_doctype: ($) =>
      seq(alias($._initial_doctype_open, "<!DOCTYPE"), $._doctype_contents),
    doctype: ($) => seq(alias(/<!doctype/i, "<!DOCTYPE"), $._doctype_contents),
    _doctype_contents: ($) =>
      seq($._doctype_head, optional($._external_declaration), $._doctype_final),
    _doctype_head: ($) =>
      seq(
        choice($._space, issue($, "doctype_gap"), $._doctype_no_gap),
        choice(
          field("name", alias($._doctype_name, $.doctype_name)),
          issue($, "invalid_doctype"),
          issue($, "doctype_name_prefix"),
          issue($, "doctype_name_eof"),
          issue($, "doctype_name_absent"),
        ),
      ),
    _doctype_final: ($) =>
      seq(
        optional($._space),
        optional(issue($, "doctype_trailing")),
        choice(">", issue($, "tag_eof")),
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
    _public_operand: ($) => choice(issue($, "bad_public"), $._id_problem),
    _system_operand: ($) =>
      choice(
        seq($._system_value, field("system_identifier", $.doctype_identifier)),
        issue($, "bad_system"),
        $._id_problem,
      ),
    _id_problem: ($) =>
      choice(
        issue($, "id_missing"),
        issue($, "id_eof"),
        issue($, "doctype_unquoted"),
      ),
    ...issueRules(
      "bad_public",
      "invalid_syntax",
      ($) => $.nonconforming_doctype_public_identifier,
    ),
    nonconforming_doctype_public_identifier: ($) =>
      field("public_identifier", $.doctype_identifier),
    ...tagIssueRules(
      "bad_system",
      ($) => $.nonconforming_doctype_system_identifier,
    ),
    nonconforming_doctype_system_identifier: ($) =>
      field("system_identifier", $.doctype_identifier),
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
      choice(seq($._pi_head, $._pi_segments), seq("<?", issue($, "pi_eof"))),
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
