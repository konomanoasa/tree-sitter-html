[
  (tag_name
    !issue)
  (tag_name_text)
] @tag

[
  (attribute_name
    !issue)
  (attribute_name_text)
] @tag.attribute

[
  (attribute_text)
  (doctype_identifier_text)
] @string

(attribute_value
  [
    "\""
    "'"
  ] @punctuation.delimiter)

(doctype_identifier
  [
    "\""
    "'"
  ] @punctuation.delimiter)

(attribute
  "=" @operator)

[
  (reference_name)
  (reference_digits)
] @character.special

(character_reference
  [
    "&"
    "&#"
    "&#x"
    "&#X"
    ";"
  ] @character.special)

(comment_text) @comment

(comment
  [
    "<!--"
    "-->"
  ] @comment)

(bogus_comment
  [
    "<"
    "/"
    "!"
    "?"
    ">"
  ] @comment)

(bogus_comment
  issue: (syntax_issue
    (invalid_syntax
      (invalid_first_character_of_tag_name
        [
          "<"
          "/"
        ] @comment))))

[
  (incorrectly_opened_comment
    [
      "<"
      "!"
    ] @comment)
  (cdata_in_html_content
    [
      "<"
      "!"
    ] @comment)
  (nested_comment
    [
      "<!--"
      "<"
      "!"
      "-"
    ] @comment)
  (abrupt_closing_of_empty_comment
    [
      "->"
      ">"
    ] @comment)
  (incorrectly_closed_comment
    "--!>" @comment)
  (invalid_first_character_of_processing_instruction_target
    ">" @comment)
]

[
  (doctype_name
    !issue)
  (doctype_name_text)
] @constant

[
  (doctype_keyword)
  (cdata_keyword)
  (processing_target
    !issue)
] @keyword

(doctype
  [
    "<"
    "!"
    ">"
  ] @punctuation.delimiter)

[
  (start_tag
    [
      "<"
      "/"
      ">"
    ] @tag.delimiter)
  (end_tag
    [
      "<"
      "/"
      ">"
    ] @tag.delimiter)
  (content_after_body
    "<" @tag.delimiter)
  (unexpected_solidus_in_tag
    "/" @tag.delimiter)
  (non_void_element_trailing_solidus
    "/" @tag.delimiter)
  (end_tag_with_trailing_solidus
    "/" @tag.delimiter)
]

(processing_instruction
  [
    "<"
    "?"
    ">"
  ] @punctuation.delimiter)

(cdata_section
  [
    "<"
    "!"
    "["
    "]"
    ">"
  ] @punctuation.delimiter)
