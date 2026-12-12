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

[
  (comment_text)
  (comment_marker)
  (comment_end)
  (declaration_open)
] @comment

(comment
  [
    "<!--"
    "-->"
  ] @comment)

(bogus_comment
  [
    "<?"
    ">"
  ] @comment)

(bogus_comment
  issue: (syntax_issue
    (invalid_syntax
      (invalid_first_character_of_tag_name
        (tag_open) @comment))))

[
  (doctype_name
    !issue)
  (doctype_name_text)
] @constant

[
  (doctype_keyword)
  (processing_target
    !issue)
] @keyword

(doctype
  "<!DOCTYPE" @keyword)

[
  (start_tag
    [
      "<"
      ">"
      "/"
      "/>"
    ] @tag.delimiter)
  (end_tag
    [
      "</"
      ">"
    ] @tag.delimiter)
  (content_after_body
    (tag_open) @tag.delimiter)
  (solidus) @tag.delimiter
]

(processing_instruction
  [
    "<?"
    "?>"
    ">"
  ] @punctuation.delimiter)

(cdata_section
  [
    "<![CDATA["
    "]]>"
  ] @punctuation.delimiter)
