#include "entities.h"
#include "tokens.h"
#include "tree_sitter/parser.h"
#include "tree_sitter/alloc.h"
#include <stddef.h>
#include <stdint.h>
#include <string.h>

static bool space(int32_t c) {
  return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f';
}
static bool is_quote(int32_t c) {
  return c == '"' || c == '\'';
}
static bool surrogate(int32_t c) {
  return c >= 0xd800 && c <= 0xdfff;
}
static bool lead_surrogate(int32_t c) {
  return c >= 0xd800 && c <= 0xdbff;
}
static bool trail_surrogate(int32_t c) {
  return c >= 0xdc00 && c <= 0xdfff;
}
static bool decode_error(int32_t c) {
  return c < 0 || surrogate(c);
}
static bool noncharacter(int32_t c) {
  return (c >= 0xfdd0 && c <= 0xfdef) || (c & 0xffff) >= 0xfffe;
}
static bool control(int32_t c) {
  return c < 32 || (c >= 127 && c <= 159);
}
static int32_t normalized(int32_t c) {
  return !c || decode_error(c) ? 0xfffd : c;
}
static bool alpha(int32_t c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}
static int32_t fold(int32_t c) {
  return c >= 'A' && c <= 'Z' ? c + 'a' - 'A' : c;
}
static int32_t take_char(TSLexer *lexer) {
  int32_t c = lexer->lookahead;
  lexer->advance(lexer, false);
  if (lead_surrogate(c) && trail_surrogate(lexer->lookahead)) {
    c = 0x10000 + ((c - 0xd800) << 10) + (lexer->lookahead - 0xdc00);
    lexer->advance(lexer, false);
  }
  return c;
}
static void advance(TSLexer *lexer) {
  take_char(lexer);
}
static bool undecoded(TSLexer *lexer) {
  int32_t c = lexer->lookahead;
  return decode_error(lead_surrogate(c) ? take_char(lexer) : c);
}
static int32_t take_lead(TSLexer *lexer) {
  lexer->mark_end(lexer);
  return take_char(lexer);
}
static void spaces(TSLexer *lexer) {
  while (space(lexer->lookahead)) advance(lexer);
}

static bool tag_end(int32_t c) {
  return space(c) || c == '/' || c == '>';
}
static bool tag_close(TSLexer *lexer) {
  return lexer->eof(lexer) || lexer->lookahead == '>';
}
static bool word_end(TSLexer *lexer) {
  return tag_close(lexer) || space(lexer->lookahead);
}
static bool name_end(TSLexer *lexer) {
  return lexer->eof(lexer) || tag_end(lexer->lookahead);
}
static bool appropriate_name(TSLexer *lexer, enum Tag tag) {
  const char *expected = tags[tag].name;
  size_t i = 0;
  bool equal = true;
  while (alpha(lexer->lookahead)) {
    if (fold(lexer->lookahead) == expected[i]) i++;
    else equal = false;
    advance(lexer);
  }
  return equal && !expected[i] && tag_end(lexer->lookahead);
}

enum { WINDOW_BYTES = 128, WINDOW_BITS = WINDOW_BYTES * 8 };

enum Space { HTML, SVG, MATH, INTEGRATION, MATH_TEXT, ANNOTATION };
// Padding makes serialized state nondeterministic.
typedef struct {
  uint16_t tag, before;
  uint8_t space;
  bool custom, optional_end, cells;
} Context;

enum {
  TAG_BYTES = (TAG_COUNT + 7) / 8,
  NAME_BYTES = 128,
  OWNER_BYTES = 768 - NAME_BYTES
};
typedef struct {
  uint32_t depth, closing, owner, previous, step, repeat;
  uint16_t size, prefix_match;
} Owners;

typedef struct {
  uint32_t token, length;
} Span;

typedef struct {
  uint64_t frame;
  Context current;
  uint8_t open[TAG_BYTES];
  uint8_t kind, script;
  bool tail, plaintext, prepare_owner, splitting;
  Span next, following;
  uint32_t remaining, base, name_bytes;
  uint8_t names[NAME_BYTES];
  Owners owners;
  uint8_t duplicate[WINDOW_BYTES];
  char owner_cache[OWNER_BYTES];
} Scanner;
typedef char ScannerStateFits
  [sizeof(Scanner) <= TREE_SITTER_SERIALIZATION_BUFFER_SIZE &&
        offsetof(Scanner, next) == offsetof(Scanner, splitting) + 1 &&
        NAME_BYTES <= UINT8_MAX &&
        TOKEN_COUNT <= 256 &&
        TAG_COUNT <= 255
      ? 1
      : -1];

static void *grow(void *p, size_t *capacity, size_t width) {
  if (*capacity > SIZE_MAX / 2 / width) return NULL;
  size_t size = *capacity ? *capacity * 2 : 16;
  void *result = ts_realloc(p, size * width);
  if (result) *capacity = size;
  return result;
}

typedef struct {
  uint8_t *bytes;
  size_t size, capacity;
  bool decoded, failed;
} Label;

static bool read_label(Label *label, TSLexer *lexer, bool attribute) {
  do {
    if (label->capacity - label->size < 3) {
      void *p = grow(label->bytes, &label->capacity, 1);
      if (!p) return false;
      label->bytes = p;
    }
    int32_t taken = take_char(lexer);
    if (decode_error(taken)) label->failed = true;
    else label->decoded = true;
    uint32_t c = (uint32_t)fold(normalized(taken));
    if (c < 128) label->bytes[label->size++] = (uint8_t)c;
    else
      for (unsigned shift = 0; shift < 21; shift += 7)
        label->bytes[label->size++] = (uint8_t)(128 | c >> shift);
  } while (!name_end(lexer) && !(attribute && lexer->lookahead == '='));
  return true;
}

static bool emit(TSLexer *lexer, unsigned symbol) {
  lexer->result_symbol = (TSSymbol)symbol;
  return true;
}
static bool emit_here(TSLexer *lexer, unsigned symbol) {
  lexer->mark_end(lexer);
  return emit(lexer, symbol);
}

static bool alnum_ascii(int32_t c) {
  return alpha(c) || (c >= '0' && c <= '9');
}

static bool has_entity(const char *name, bool exact) {
  size_t length = strlen(name) + exact;
  size_t lo = 0, hi = sizeof(entities) / sizeof(*entities);
  while (lo < hi) {
    size_t mid = lo + (hi - lo) / 2;
    int order = strncmp(name, entities[mid], length);
    if (!order) return true;
    if (order < 0) hi = mid;
    else lo = mid + 1;
  }
  return false;
}

static bool space_entity(const char *name, bool exact) {
  size_t length = strlen(name) + exact;
  return !strncmp(name, "Tab;", length) || !strncmp(name, "NewLine;", length);
}

static int digit_value(int32_t c, bool hex) {
  if (c >= '0' && c <= '9') return c - '0';
  c = fold(c);
  if (hex && c >= 'a' && c <= 'f') return c - 'a' + 10;
  return -1;
}

typedef struct {
  uint32_t value, length, radix;
} ReferenceNumber;

static ReferenceNumber reference_number(TSLexer *lexer) {
  advance(lexer);
  bool hex = fold(lexer->lookahead) == 'x';
  if (hex) advance(lexer);
  ReferenceNumber number = {.radix = hex ? 16u : 10u};
  int digit;
  while ((digit = digit_value(lexer->lookahead, hex)) >= 0) {
    if (number.value <= 0x10ffff)
      number.value = number.value * number.radix + (unsigned)digit;
    number.length++;
    advance(lexer);
  }
  return number;
}
static bool extendable(ReferenceNumber number) {
  return number.value <= 0x10ffff / number.radix;
}
static unsigned number_kind(ReferenceNumber number, bool eof) {
  if (!number.length) return eof ? DIGITS_EOF : DIGITS_ABSENT;
  uint32_t value = number.value;
  bool prefix = eof && extendable(number);
  if (!value) return prefix ? REF_NULL_PREFIX : REF_NULL;
  if (value > 0x10ffff) return REF_LARGE;
  int32_t c = (int32_t)value;
  if (surrogate(c)) return prefix ? REF_SURROGATE_PREFIX : REF_SURROGATE;
  if (noncharacter(c))
    return prefix ? REF_NONCHARACTER_PREFIX : REF_NONCHARACTER;
  if (control(c) && c != '\t' && c != '\n' && c != '\f')
    return prefix ? REF_CONTROL_PREFIX : REF_CONTROL;
  return REF_DIGITS;
}

static bool can_complete_space(ReferenceNumber number) {
  const unsigned blanks[] = {'\t', '\n', '\f', '\r', ' '};
  for (size_t i = 0; i < sizeof(blanks) / sizeof(*blanks); i++)
    if (number.value == blanks[i] / number.radix) return true;
  return false;
}

typedef struct {
  unsigned kind;
  uint32_t length, read;
  bool whitespace, space_prefix, extendable;
} Reference;

static Reference numeric_reference(TSLexer *lexer) {
  ReferenceNumber number = reference_number(lexer);
  bool eof = lexer->eof(lexer);
  return (
    Reference
  ){.kind = number_kind(number, eof),
    .length = number.length,
    .read = number.length,
    .whitespace = space((int32_t)number.value),
    .space_prefix = eof && can_complete_space(number),
    .extendable = extendable(number)};
}

static Reference named_reference(TSLexer *lexer, bool attribute) {
  Reference r = {0};
  char name[40] = {0};
  uint32_t legacy = 0;
  while (alnum_ascii(lexer->lookahead)) {
    if (r.length < sizeof(name) - 2) {
      name[r.length] = (char)lexer->lookahead;
      if (has_entity(name, true)) legacy = r.length + 1;
    }
    advance(lexer);
    r.length++;
  }
  bool eof = lexer->eof(lexer);
  r.space_prefix = eof && space_entity(name, false);
  if (lexer->lookahead == ';' && r.length < sizeof(name) - 1) {
    name[r.length] = ';';
    r.whitespace = space_entity(name, true);
    if (has_entity(name, true)) {
      r.kind = REF_NAME;
      return r;
    }
  }
  if (!legacy) {
    if (r.length && lexer->lookahead == ';') r.kind = REF_UNKNOWN;
  } else if (!attribute || (legacy == r.length && lexer->lookahead != '=')) {
    r.kind = REF_NAME;
    r.extendable = has_entity(name, false);
    r.read = r.length;
    r.length = legacy;
  }
  return r;
}

static Reference read_reference(TSLexer *lexer, bool attribute) {
  advance(lexer);
  return lexer->lookahead == '#' ? numeric_reference(lexer)
                                 : named_reference(lexer, attribute);
}

static bool segment(
  Scanner *s,
  TSLexer *lexer,
  unsigned begin,
  unsigned body,
  uint32_t size,
  unsigned terminal,
  unsigned delimiter
) {
  if (!s) return true;
  s->next = (Span){terminal, delimiter};
  if (size) {
    s->following = s->next;
    s->next = (Span){body, size};
  }
  return emit(lexer, begin);
}

static unsigned char_problem(int32_t c) {
  if (!c) return NULL_SOURCE;
  if (decode_error(c)) return DECODE_ERROR;
  if (noncharacter(c)) return NONCHARACTER_SOURCE;
  if (control(c) && !space(c)) return CONTROL_SOURCE;
  return 0;
}
static bool scan_comment(Scanner *s, TSLexer *lexer, bool initial) {
  unsigned terminal = COMMENT_EOF, delimiter = 0;
  uint32_t tail = 0, length = 0;
  while (!delimiter && !lexer->eof(lexer)) {
    int32_t c = take_char(lexer);
    if (s && char_problem(c)) {
      terminal = 0;
      break;
    }
    tail = (tail << 8) | ((uint32_t)c < 128 ? (uint32_t)c : 0);
    length++;
    if (
      initial &&
      ((length == 1 && tail == '>') || (length == 2 && tail == 0x2d3e))
    ) {
      terminal = COMMENT_ABRUPT;
      delimiter = length;
    } else if ((tail & 0xffffff) == 0x2d2d3e) {
      terminal = 0;
      delimiter = 3;
    } else if (tail == 0x2d2d213e) {
      terminal = COMMENT_INCORRECT;
      delimiter = 4;
    } else if (s && tail == 0x3c212d2d && !tag_close(lexer)) {
      terminal = COMMENT_NESTED;
      delimiter = 4;
    }
  }
  length -= delimiter;
  if (terminal == COMMENT_NESTED) {
    unsigned extra = 0;
    while (extra < 2 && lexer->lookahead == '-') {
      advance(lexer);
      extra++;
    }
    if (lexer->lookahead == '!') advance(lexer);
    if (lexer->lookahead == '>' && extra < 2)
      terminal = extra ? COMMENT_NESTED_ONE_DASH : COMMENT_NESTED_NO_DASH;
  }
  return segment(
    s,
    lexer,
    initial ? COMMENT_BEGIN : COMMENT_RESUME,
    COMMENT_CONTENT,
    length,
    terminal,
    0
  );
}

static bool scan_pi(Scanner *s, TSLexer *lexer, bool after_target) {
  if (after_target && space(lexer->lookahead)) return false;
  unsigned begin = PI_BEGIN;
  uint32_t n = 0, questions = 0;
  while (!tag_close(lexer)) {
    int32_t c = take_char(lexer);
    if (after_target && n == 1 && !decode_error(c)) begin = PI_GAP;
    if (c && char_problem(c)) return segment(s, lexer, begin, PI_DATA, n, 0, 0);
    questions = c == '?' ? questions + 1 : 0;
    n++;
  }
  if (lexer->lookahead == '>' && questions) {
    n--;
    if (questions > 1)
      return segment(s, lexer, begin, PI_DATA, n - 1, PI_TRAILING_QUESTION, 1);
  }
  return segment(s, lexer, begin, PI_DATA, n, 0, 0);
}

typedef struct {
  Label label;
  enum Tag tag;
  bool unfinished;
} TagName;

static bool equal_label(const Label *label, const void *bytes, size_t size) {
  return label->size == size && !memcmp(label->bytes, bytes, size);
}

static bool spelled(const TagName *name, const char *s) {
  return equal_label(&name->label, s, strlen(s));
}

static bool read_tag_name(TSLexer *lexer, TagName *name) {
  if (!read_label(&name->label, lexer, false)) return false;
  name->unfinished = lexer->eof(lexer);
  uint8_t first = *name->label.bytes;
  unsigned tag = 0;
  while (
    tag < TAG_other &&
    (first != (uint8_t)*tags[tag].name || !spelled(name, tags[tag].name))
  )
    tag++;
  name->tag = (enum Tag)tag;
  return true;
}

static bool cut_from(const TagName *name, const void *whole, size_t size) {
  const Label *label = &name->label;
  return label->size < size && !memcmp(label->bytes, whole, label->size);
}
static bool extends_name(const TagName *name, enum Tag tag) {
  return cut_from(name, tags[tag].name, strlen(tags[tag].name));
}

static bool extends_section(const TagName *name) {
  return extends_name(name, TAG_html) ||
    extends_name(name, TAG_head) ||
    extends_name(name, TAG_body);
}

static bool custom_name(const TagName *name) {
  if (!memchr(name->label.bytes, '-', name->label.size)) return false;
  static const char *const reserved[] = {
    "annotation-xml",
    "color-profile",
    "font-face",
    "font-face-src",
    "font-face-uri",
    "font-face-format",
    "font-face-name",
    "missing-glyph"
  };
  for (size_t i = 0; i < sizeof(reserved) / sizeof(*reserved); i++)
    if (spelled(name, reserved[i])) return false;
  return true;
}
static bool take(TSLexer *lexer, const char *expected, bool insensitive) {
  while (
    *expected &&
    (insensitive ? fold(lexer->lookahead) : lexer->lookahead) == *expected
  ) {
    advance(lexer);
    expected++;
  }
  return !*expected;
}

static int32_t attribute_character(TSLexer *lexer) {
  int32_t c = take_char(lexer);
  if (c != '&') return fold(c);
  if (lexer->lookahead == '#') {
    ReferenceNumber number = reference_number(lexer);
    if (lexer->lookahead == ';') advance(lexer);
    return fold((int32_t)number.value);
  }
  bool solidus = lexer->lookahead == 's';
  if (!take(lexer, solidus ? "sol;" : "plus;", false)) return -1;
  return solidus ? '/' : '+';
}

static bool read_value(TSLexer *lexer) {
  advance(lexer);
  spaces(lexer);
  int32_t quote = is_quote(lexer->lookahead) ? lexer->lookahead : 0;
  if (quote) advance(lexer);
  const char *first = "text/html", *second = "application/xhtml+xml";
  while (
    quote ? !lexer->eof(lexer) && lexer->lookahead != quote : !word_end(lexer)
  ) {
    int32_t c = attribute_character(lexer);
    first = first && *first && *first == c ? first + 1 : NULL;
    second = second && *second && *second == c ? second + 1 : NULL;
  }
  if (quote && !lexer->eof(lexer)) advance(lexer);
  return (first && !*first) || (second && !*second);
}

typedef struct {
  size_t offset, size;
  uint32_t index;
  const uint8_t *bytes;
} Name;
typedef struct {
  Label label;
  Name *names;
  size_t count, capacity;
  uint32_t total;
} Attributes;

static bool save_attribute(Attributes *a, size_t offset) {
  if (a->count == a->capacity) {
    void *p = grow(a->names, &a->capacity, sizeof(*a->names));
    if (!p) return false;
    a->names = p;
  }
  a->names[a->count++] = (Name){offset, a->label.size - offset, a->total, NULL};
  return true;
}

static bool next_attribute(TSLexer *lexer, bool *self_closing) {
  spaces(lexer);
  while (lexer->lookahead == '/') {
    advance(lexer);
    *self_closing = lexer->lookahead == '>';
    spaces(lexer);
  }
  return !tag_close(lexer);
}

static bool collect_attributes(Attributes *a, TSLexer *lexer, uint32_t limit) {
  bool self_closing;
  while (a->total < limit && next_attribute(lexer, &self_closing)) {
    size_t offset = a->label.size;
    a->label.decoded = a->label.failed = false;
    if (!read_label(&a->label, lexer, true)) return false;
    if (!a->label.failed && !save_attribute(a, offset)) return false;
    spaces(lexer);
    bool assigned = lexer->lookahead == '=';
    if (assigned) read_value(lexer);
    a->total += assigned || a->label.decoded;
  }
  return true;
}

static bool same_name(const Name *a, const Name *b) {
  return a->size == b->size && !memcmp(a->bytes, b->bytes, a->size);
}
static bool name_before(const Name *a, const Name *b) {
  if (a->size != b->size) return a->size < b->size;
  const int order = memcmp(a->bytes, b->bytes, a->size);
  return order ? order < 0 : a->index < b->index;
}

static void sift_down(Name *names, size_t count, size_t i) {
  const Name parent = names[i];
  while (i < count / 2) {
    size_t child = 2 * i + 1;
    if (child + 1 < count && name_before(&names[child], &names[child + 1]))
      child++;
    if (!name_before(&parent, &names[child])) break;
    names[i] = names[child];
    i = child;
  }
  names[i] = parent;
}

static void sort_names(Name *names, size_t count) {
  for (size_t i = count / 2; i > 0; i--) sift_down(names, count, i - 1);
  while (count > 1) {
    const Name largest = names[0];
    names[0] = names[--count];
    names[count] = largest;
    sift_down(names, count, 0);
  }
}

static bool plan_duplicates(Scanner *s, TSLexer *lexer, bool first) {
  Attributes a = {0};
  bool ok = collect_attributes(&a, lexer, first ? UINT32_MAX : s->remaining);
  if (ok && a.count) {
    for (size_t i = 0; i < a.count; i++)
      a.names[i].bytes = a.label.bytes + a.names[i].offset;
    sort_names(a.names, a.count);
    for (size_t i = 1; i < a.count; i++) {
      uint32_t pos = a.names[i].index;
      if (pos >= s->remaining && same_name(&a.names[i - 1], &a.names[i]))
        s->remaining = pos + 1;
    }
    s->base = s->remaining > WINDOW_BITS ? s->remaining - WINDOW_BITS : 0;
    memset(s->duplicate, 0, sizeof(s->duplicate));
    for (size_t i = 1; i < a.count; i++) {
      uint32_t pos = a.names[i].index;
      if (pos < s->base || !same_name(&a.names[i - 1], &a.names[i])) continue;
      pos -= s->base;
      s->duplicate[pos / 8] |= (uint8_t)(1u << (pos % 8));
    }
  }
  ts_free(a.names);
  ts_free(a.label.bytes);
  return ok && (first || a.total);
}

typedef struct {
  bool html_encoding, self_closing;
} TagTail;

static TagTail tag_tail(TSLexer *lexer, bool annotation) {
  TagTail result = {0};
  while (next_attribute(lexer, &result.self_closing)) {
    const char *key = "encoding";
    bool encoding = annotation;
    do {
      if (*key && *key == fold(lexer->lookahead)) key++;
      else encoding = false;
      advance(lexer);
    } while (!name_end(lexer) && lexer->lookahead != '=');
    encoding = encoding && !*key;
    if (encoding) annotation = false;
    spaces(lexer);
    if (lexer->lookahead == '=' && read_value(lexer) && encoding)
      result.html_encoding = true;
  }
  if (!lexer->eof(lexer)) advance(lexer);
  return result;
}

static bool html_element(Context c, enum Tag tag) {
  return c.space == HTML && c.tag == tag;
}
static enum Space child_space(Context parent, const TagName *name) {
  enum Space space = (enum Space)parent.space;
  if (space == MATH_TEXT)
    space =
      spelled(name, "mglyph") || spelled(name, "malignmark") ? MATH : HTML;
  if (space == ANNOTATION) space = name->tag == TAG_svg ? SVG : MATH;
  if (space == INTEGRATION) space = HTML;
  if (space == HTML) {
    if (name->tag == TAG_svg) return SVG;
    if (name->tag == TAG_math) return MATH;
    return HTML;
  }
  if (
    space == SVG &&
    (spelled(name, "foreignobject") ||
      spelled(name, "desc") ||
      name->tag == TAG_title)
  )
    return INTEGRATION;
  if (space == MATH) {
    if (spelled(name, "annotation-xml")) return ANNOTATION;
    if (
      spelled(name, "mi") ||
      spelled(name, "mo") ||
      spelled(name, "mn") ||
      spelled(name, "ms") ||
      spelled(name, "mtext")
    )
      return MATH_TEXT;
  }
  return space;
}
static bool metadata(enum Tag tag) {
  switch (tag) {
    case TAG_base:
    case TAG_link:
    case TAG_meta:
    case TAG_noscript:
    case TAG_script:
    case TAG_style:
    case TAG_template:
    case TAG_title:
      return true;
    default:
      return false;
  }
}
static bool closes_p(enum Tag t) {
  switch (t) {
    case TAG_address:
    case TAG_article:
    case TAG_aside:
    case TAG_blockquote:
    case TAG_dialog:
    case TAG_details:
    case TAG_div:
    case TAG_dl:
    case TAG_fieldset:
    case TAG_figcaption:
    case TAG_figure:
    case TAG_footer:
    case TAG_form:
    case TAG_h1:
    case TAG_h2:
    case TAG_h3:
    case TAG_h4:
    case TAG_h5:
    case TAG_h6:
    case TAG_header:
    case TAG_hgroup:
    case TAG_hr:
    case TAG_main:
    case TAG_menu:
    case TAG_nav:
    case TAG_ol:
    case TAG_p:
    case TAG_pre:
    case TAG_search:
    case TAG_section:
    case TAG_ul:
    case TAG_table:
      return true;
    default:
      return false;
  }
}
static bool table_structure(enum Tag tag) {
  switch (tag) {
    case TAG_caption:
    case TAG_col:
    case TAG_colgroup:
    case TAG_tbody:
    case TAG_td:
    case TAG_tfoot:
    case TAG_th:
    case TAG_thead:
    case TAG_tr:
      return true;
    default:
      return false;
  }
}

static bool section_name(enum Tag tag) {
  return tag == TAG_html || tag == TAG_head || tag == TAG_body;
}
static bool row_group(enum Tag tag) {
  return tag == TAG_tbody || tag == TAG_thead || tag == TAG_tfoot;
}
static bool cell(enum Tag tag) {
  return tag == TAG_td || tag == TAG_th;
}
static bool paragraph_end(Context parent) {
  if (parent.space != HTML || parent.custom) return false;
  switch (parent.tag) {
    case TAG_a:
    case TAG_audio:
    case TAG_del:
    case TAG_ins:
    case TAG_map:
    case TAG_noscript:
    case TAG_video:
      return false;
    default:
      return true;
  }
}
enum Omission {
  ITEM = 1,
  DEFINITION = 2,
  PARAGRAPH = 4,
  RUBY = 8,
  OPTION = 16,
  GROUP = 32,
  ROW_GROUP = 64,
  ROW = 128,
  CELL = 256,
  CAPTION = 512,
  COLUMNS = 1024,
  HEAD = 2048
};

static Context context(Context parent, const TagName *name, enum Space space) {
  Context c = {.tag = (uint16_t)name->tag, .space = (uint8_t)space};
  if (space != HTML) return c;
  unsigned before = 0;
  bool end = true;
  switch (name->tag) {
    case TAG_html:
    case TAG_body:
      break;
    case TAG_head:
      before = HEAD;
      break;
    case TAG_li:
      before = ITEM;
      break;
    case TAG_dt:
    case TAG_dd:
      before = DEFINITION;
      end = name->tag == TAG_dd;
      break;
    case TAG_p:
      before = PARAGRAPH;
      end = paragraph_end(parent);
      break;
    case TAG_rp:
    case TAG_rt:
      before = RUBY;
      break;
    case TAG_option:
      before = OPTION;
      break;
    case TAG_optgroup:
      before = GROUP;
      break;
    case TAG_thead:
    case TAG_tbody:
      before = ROW_GROUP;
      end = name->tag == TAG_tbody;
      break;
    case TAG_tfoot:
      break;
    case TAG_tr:
      before = ROW;
      break;
    case TAG_td:
    case TAG_th:
      before = CELL;
      break;
    case TAG_caption:
      before = CAPTION;
      break;
    case TAG_colgroup:
      before = COLUMNS;
      break;
    default:
      c.custom = custom_name(name);
      return c;
  }
  c.optional_end = end;
  c.before = (uint16_t)(before | (end ? parent.before : 0));
  return c;
}

static bool omitted_before(Context c, enum Tag next) {
  unsigned mask = c.before;
  if (section_name(next)) return (mask & HEAD) && next == TAG_body;
  return ((mask & ITEM) && next == TAG_li) ||
    ((mask & DEFINITION) && (next == TAG_dt || next == TAG_dd)) ||
    ((mask & PARAGRAPH) && closes_p(next)) ||
    ((mask & RUBY) && (next == TAG_rp || next == TAG_rt)) ||
    ((mask & OPTION) && next == TAG_option) ||
    ((mask & (OPTION | GROUP)) && (next == TAG_optgroup || next == TAG_hr)) ||
    ((mask & ROW_GROUP) && (next == TAG_tbody || next == TAG_tfoot)) ||
    ((mask & ROW) && next == TAG_tr) ||
    ((mask & CELL) && cell(next)) ||
    ((mask & CAPTION) && table_structure(next)) ||
    ((mask & COLUMNS) && next != TAG_col && next != TAG_template) ||
    ((mask & HEAD) && !metadata(next));
}

static unsigned kind_for(Context c) {
  if (c.space != HTML) return KIND_FOREIGN;
  if (c.tag == TAG_html) return 0;
  if (c.tag == TAG_head) return KIND_HEAD;
  if (c.tag == TAG_table) return KIND_TABLE;
  if (c.tag == TAG_colgroup) return KIND_COLGROUP;
  if (row_group((enum Tag)c.tag)) return KIND_GROUP;
  switch (tags[c.tag].kind) {
    case VOID:
      return KIND_VOID;
    case PLAIN:
    case RAWTEXT:
      return KIND_RAW;
    case RCDATA:
      return KIND_RCDATA;
    case SCRIPT:
      return KIND_SCRIPT;
    default:
      return KIND_NORMAL;
  }
}

static bool bad_attr(int32_t c) {
  return is_quote(c) || c == '<';
}
static bool bad_bare(int32_t c) {
  return bad_attr(c) || c == '=' || c == '`';
}
static bool text_char(int32_t c, unsigned token) {
  if (char_problem(c)) return false;
  switch (token) {
    case DATA_TEXT:
      return c != '&' && c != '<';
    case DOUBLE_TEXT:
      return c != '&' && c != '"';
    case SINGLE_TEXT:
      return c != '&' && c != '\'';
    case BARE_TEXT:
      return c != '&' && !bad_bare(c) && c != '>' && !space(c);
    case ID_DOUBLE_TEXT:
      return c != '>' && c != '"';
    case ID_SINGLE_TEXT:
      return c != '>' && c != '\'';
    default:
      return c != '>';
  }
}

static bool text_run(Scanner *s, TSLexer *lexer, unsigned token, int32_t c) {
  bool data = token == DATA_TEXT;
  for (;;) {
    if (data && !space(c)) s->current.cells = false;
    if (data && s->tail && !space(lexer->lookahead)) break;
    if (lead_surrogate(lexer->lookahead)) {
      c = take_lead(lexer);
      if (!text_char(c, token)) return emit(lexer, token);
    } else if (text_char(lexer->lookahead, token)) c = take_char(lexer);
    else break;
  }
  return emit_here(lexer, token);
}

static bool problem_run(TSLexer *lexer, unsigned problem) {
  for (;;) {
    if (lead_surrogate(lexer->lookahead)) {
      if (char_problem(take_lead(lexer)) != problem)
        return emit(lexer, problem);
    } else if (!lexer->eof(lexer) && char_problem(lexer->lookahead) == problem)
      advance(lexer);
    else return emit_here(lexer, problem);
  }
}

static bool scan_name(Scanner *s, TSLexer *lexer, const bool *valid) {
  bool tag = valid[TAG_FULL_NAME], adjacent = valid[ATTR_GAP];
  uint32_t n = 0;
  bool invalid = false, decoded = false;
  do {
    int32_t c = take_char(lexer);
    decoded |= !decode_error(c);
    if (adjacent && decoded && !n) return emit(lexer, ATTR_GAP);
    invalid |= char_problem(c) || (!tag && (bad_attr(c) || c == '='));
    n++;
  } while (!name_end(lexer) && (tag || lexer->lookahead != '='));
  if (valid[DUPLICATE_PREFIX] && lexer->eof(lexer))
    return emit(lexer, DUPLICATE_PREFIX);
  if (!invalid) return emit_here(lexer, tag ? TAG_FULL_NAME : ATTR_FULL_NAME);
  if (!decoded) spaces(lexer);
  bool bare = !decoded && lexer->lookahead != '=';
  if (bare) s->next = (Span){DECODE_ERROR, n};
  if (bare || adjacent) return emit(lexer, UNDECODED_BEGIN);
  s->splitting = true;
  s->next = (Span){tag ? TAG_NAME_END : ATTR_NAME_END, n};
  return emit(lexer, tag ? TAG_PARTS : ATTR_PARTS);
}

static unsigned name_part(int32_t c, unsigned end) {
  unsigned token = char_problem(c);
  if (token) return token;
  if (end == FRAGMENT_END) return FRAGMENT_TEXT;
  if (end == TAG_NAME_END) return TAG_NAME_TEXT;
  if (c == '=') return ATTR_EQUALS;
  return bad_attr(c) ? ATTR_INVALID : ATTR_NAME_TEXT;
}
static bool next_part(Scanner *s, TSLexer *lexer) {
  unsigned end = s->next.token;
  if (!s->next.length) {
    s->splitting = false;
    s->next = (Span){0};
    return emit(lexer, end);
  }
  unsigned token = name_part(take_char(lexer), end);
  for (s->next.length--; s->next.length; s->next.length--) {
    if (lead_surrogate(lexer->lookahead)) {
      if (name_part(take_lead(lexer), end) != token) return emit(lexer, token);
    } else if (name_part(lexer->lookahead, end) == token) advance(lexer);
    else break;
  }
  return emit_here(lexer, token);
}

static bool emit_lexeme(
  Scanner *s,
  TSLexer *lexer,
  unsigned token,
  uint32_t length,
  bool parts
) {
  s->splitting = parts;
  s->next = (Span){parts ? FRAGMENT_END : FRAGMENT_WHOLE, length};
  return emit(lexer, token);
}

static bool scan_doctype_text(
  Scanner *s,
  TSLexer *lexer,
  int32_t c,
  const char *expected,
  unsigned token
) {
  bool name = token == INVALID_DOCTYPE;
  uint32_t length = 0, matched = 0, size = 0;
  bool readable = false, problem = false, parts = false;
  for (;; c = take_char(lexer)) {
    bool failed = decode_error(c);
    if (matched == length++) {
      if (expected[matched] && fold(c) == expected[matched]) matched++;
      else if (failed) token = UNDECIDED_DOCTYPE;
    }
    if (matched == length && !name && !expected[matched])
      return emit_here(
        lexer,
        *expected == 'p' ? PUBLIC_KEYWORD : SYSTEM_KEYWORD
      );
    readable |= !failed;
    problem |= char_problem(c) != 0;
    if (name || (!failed && !space(c))) {
      size = length;
      parts = problem;
    }
    if (name ? word_end(lexer) : tag_close(lexer)) break;
  }
  if (!readable) return emit_here(lexer, DECODE_ERROR);
  if (matched == length) {
    if (!expected[matched]) return emit_here(lexer, DOCTYPE_NAME);
    if (lexer->eof(lexer))
      return emit_here(
        lexer,
        name ? DOCTYPE_NAME_PREFIX : DOCTYPE_KEYWORD_PREFIX
      );
  }
  return emit_lexeme(s, lexer, token, size, parts);
}

static bool
scan_doctype(Scanner *s, TSLexer *lexer, const bool *valid, int32_t c) {
  bool failed = decode_error(c);
  if (valid[DOCTYPE_GAP] && !failed) return emit(lexer, DOCTYPE_GAP);
  if (valid[ID_GAP] && is_quote(c)) return emit(lexer, ID_GAP);
  if (valid[DOCTYPE_NAME])
    return scan_doctype_text(s, lexer, c, "html", INVALID_DOCTYPE);
  if (failed) return problem_run(lexer, DECODE_ERROR);
  if (valid[DOCTYPE_JUNK]) {
    const char *expected = fold(c) == 'p' ? "public" : "system";
    return scan_doctype_text(s, lexer, c, expected, DOCTYPE_JUNK);
  }
  if (valid[DOCTYPE_TRAILING])
    return scan_doctype_text(s, lexer, c, "", DOCTYPE_TRAILING);
  if (!is_quote(c)) return scan_doctype_text(s, lexer, c, "", DOCTYPE_UNQUOTED);
  if (!valid[SYSTEM_VALUE]) return false;
  bool compatible = take(lexer, "about:legacy-compat", false);
  if (compatible && (tag_close(lexer) || lexer->lookahead == c))
    return emit(lexer, SYSTEM_VALUE);
  if (lexer->eof(lexer)) return emit(lexer, BAD_SYSTEM_PREFIX);
  return undecoded(lexer) && emit(lexer, SYSTEM_VALUE);
}

static bool declaration_open(TSLexer *lexer, const bool *valid) {
  advance(lexer);
  bool foreign = valid[CDATA_OPEN];
  bool completable = true;
  if (lexer->lookahead == '-') {
    if (take(lexer, "--", false)) return false;
  } else if (fold(lexer->lookahead) == 'd') {
    if (take(lexer, "doctype", true)) return emit(lexer, DOCTYPE_OPEN);
  } else if (lexer->lookahead == '[') {
    completable = foreign;
    if (take(lexer, "[CDATA[", false)) {
      return emit(lexer, foreign ? CDATA_OPEN : BOGUS_CDATA);
    }
  }
  if (!completable) return emit(lexer, BOGUS_DECLARATION);
  if (lexer->eof(lexer)) return emit(lexer, DECLARATION_PREFIX);
  return !undecoded(lexer) && emit(lexer, BOGUS_DECLARATION);
}

static bool bogus_pi_target(Scanner *s, TSLexer *lexer) {
  if (!alpha(lexer->lookahead) && lexer->lookahead != '_') {
    if (lexer->lookahead == '>') return emit(lexer, BOGUS_PI);
    int32_t c = take_char(lexer);
    if (decode_error(c)) return emit(lexer, BOGUS_PI);
    unsigned width = 1 + (c == '\r' && lexer->lookahead == '\n');
    return segment(s, lexer, BOGUS_PI, 0, 0, FIRST_BAD_PI, width);
  }
  char target[16] = {0};
  uint32_t length = 0;
  while (
    alnum_ascii(lexer->lookahead) ||
    lexer->lookahead == '-' ||
    lexer->lookahead == '_'
  ) {
    if (length < sizeof(target) - 1)
      target[length] = (char)fold(lexer->lookahead);
    length++;
    advance(lexer);
  }
  if (lexer->eof(lexer)) return false;
  if (word_end(lexer) || lexer->lookahead == '?') {
    if (strcmp(target, "xml") && strcmp(target, "xml-stylesheet")) return false;
    return segment(s, lexer, BOGUS_PI, RESERVED_PI, length, 0, 0);
  }
  if (decode_error(take_char(lexer)))
    return segment(s, lexer, BOGUS_PI, BOGUS_PI_TARGET, length, 0, 0);
  return segment(s, lexer, BOGUS_PI, BOGUS_PI_TARGET, length, BAD_PI, 1);
}

static bool scan_cdata(Scanner *s, TSLexer *lexer) {
  uint32_t n = 0;
  unsigned brackets = 0;
  while (!lexer->eof(lexer)) {
    int32_t c = take_char(lexer);
    if (s && char_problem(c))
      return segment(s, lexer, CDATA_BEGIN, CDATA_TEXT, n, 0, 0);
    n++;
    if (c == '>' && brackets >= 2)
      return segment(s, lexer, CDATA_BEGIN, CDATA_TEXT, n - 3, 0, 0);
    brackets = c == ']' ? brackets + 1 : 0;
  }
  return segment(s, lexer, CDATA_BEGIN, CDATA_TEXT, n, CDATA_EOF, 0);
}

static bool ends_script_escape(TSLexer *lexer) {
  if (lexer->lookahead != '-') return false;
  do {
    advance(lexer);
  } while (lexer->lookahead == '-');
  return lexer->lookahead == '>';
}

enum RawResult { MORE_TEXT, RAW_END, RAW_EOF };
static enum RawResult raw_content(
  TSLexer *lexer,
  enum Tag tag,
  uint8_t *script,
  bool planning,
  bool consumed
) {
  enum { DATA, ESCAPED, DOUBLE_ESCAPED };
  for (;; consumed = true) {
    if (!planning) lexer->mark_end(lexer);
    if (lexer->eof(lexer)) return consumed ? MORE_TEXT : RAW_EOF;
    if (!planning && lead_surrogate(lexer->lookahead)) {
      if (char_problem(take_char(lexer))) return MORE_TEXT;
      continue;
    }
    if (
      !planning &&
      (char_problem(lexer->lookahead) ||
        (tags[tag].kind == RCDATA && lexer->lookahead == '&'))
    )
      return MORE_TEXT;
    if (lexer->lookahead == '-') {
      advance(lexer);
      if (ends_script_escape(lexer)) *script = DATA;
    } else if (lexer->lookahead == '<' && tags[tag].kind != PLAIN) {
      advance(lexer);
      if (lexer->lookahead == '/') {
        advance(lexer);
        if (!appropriate_name(lexer, tag)) continue;
        if (*script != DOUBLE_ESCAPED) {
          if (!planning && consumed) return MORE_TEXT;
          *script = DATA;
          return RAW_END;
        }
        *script = ESCAPED;
      } else if (tag == TAG_script && *script == DATA) {
        if (take(lexer, "!-", false) && lexer->lookahead == '-')
          *script = ends_script_escape(lexer) ? DATA : ESCAPED;
      } else if (*script == ESCAPED && appropriate_name(lexer, TAG_script)) {
        *script = DOUBLE_ESCAPED;
      }
    } else advance(lexer);
  }
}

static bool is_open(const Scanner *s, enum Tag tag) {
  return s->open[tag / 8] & (1u << (tag % 8));
}

static enum Tag implied_group(Context parent, enum Tag next) {
  if (html_element(parent, TAG_table)) {
    if (next == TAG_col) return TAG_colgroup;
    if (next == TAG_tr) return TAG_tbody;
  }
  return TAG_COUNT;
}
static char *put_number(char *p, uint64_t value) {
  while (value >= 128) {
    *p++ = (char)((value & 127) | 128);
    value >>= 7;
  }
  *p++ = (char)value;
  return p;
}

static uint64_t get_number(const char **input) {
  uint64_t value = 0;
  unsigned shift = 0, byte;
  do {
    byte = (uint8_t)*(*input)++;
    value |= (uint64_t)(byte & 127) << shift;
    shift += 7;
  } while (byte & 128);
  return value;
}
static void cache_ends(Scanner *s, const uint32_t *ends, size_t count) {
  Owners *owners = &s->owners;
  uint32_t previous = 0;
  for (size_t i = 0; i < count;) {
    uint32_t step = ends[i] - previous;
    size_t end = i + 1;
    while (end < count && ends[end] - ends[end - 1] == step) end++;
    bool repeated = end - i > 1;
    uint32_t zigzag = (step << 1) ^ (0u - (step >> 31));
    char record[10];
    char *p = put_number(record, (uint64_t)zigzag * 2 + repeated);
    if (repeated) p = put_number(p, end - i - 2);
    size_t n = (size_t)(p - record);
    if (n > (size_t)OWNER_BYTES - owners->size) break;
    memcpy(s->owner_cache + owners->size, record, n);
    owners->size += (uint16_t)n;
    previous = ends[end - 1];
    i = end;
  }
}

typedef struct {
  Context context;
  TagName name;
  size_t index;
} Opening;

typedef struct {
  Opening *items;
  size_t depth, capacity;
  uint32_t *ends;
  size_t count, end_capacity;
} Lookahead;

static void drop_opening(Lookahead *a, uint32_t result) {
  Opening *open = &a->items[--a->depth];
  if (open->name.tag == TAG_other) a->ends[open->index] = result;
  ts_free(open->name.label.bytes);
}

static bool push_opening(Lookahead *a, Context c, TagName *name) {
  if (a->depth == a->capacity) {
    void *p = grow(a->items, &a->capacity, sizeof(*a->items));
    if (!p) return false;
    a->items = p;
  }
  if (a->count == a->end_capacity) {
    void *p = grow(a->ends, &a->end_capacity, sizeof(*a->ends));
    if (!p) return false;
    a->ends = p;
  }
  a->items[a->depth++] = (Opening){c, *name, a->count};
  name->label.bytes = NULL;
  if (name->tag == TAG_other) a->count++;
  return true;
}

static void skip_through_close(TSLexer *lexer) {
  while (!tag_close(lexer)) advance(lexer);
  if (!lexer->eof(lexer)) advance(lexer);
}

static void skip_markup(TSLexer *lexer, bool foreign) {
  if (lexer->lookahead == '!') {
    advance(lexer);
    if (lexer->lookahead == '-') {
      if (take(lexer, "--", false)) {
        scan_comment(NULL, lexer, true);
        return;
      }
    } else if (foreign && take(lexer, "[CDATA[", false)) {
      scan_cdata(NULL, lexer);
      return;
    }
  }
  skip_through_close(lexer);
}

static bool matches(const TagName *a, const TagName *b) {
  return a->tag == b->tag &&
    (a->tag != TAG_other ||
      equal_label(&a->label, b->label.bytes, b->label.size));
}

static size_t name_start(const Scanner *s, size_t end) {
  return end - 2 - s->names[end - 2];
}

static bool save_name(Scanner *s, const Label *label) {
  if (s->owners.depth) return false;
  size_t end = s->name_bytes;
  if (
    end &&
    s->names[end - 1] < UINT8_MAX &&
    equal_label(label, s->names + name_start(s, end), s->names[end - 2])
  ) {
    s->names[end - 1]++;
    return true;
  }
  if (label->size + 2 > sizeof(s->names) - end) return false;
  memcpy(s->names + end, label->bytes, label->size);
  end += label->size;
  s->names[end++] = (uint8_t)label->size;
  s->names[end++] = 1;
  s->name_bytes = (uint32_t)end;
  return true;
}

static void pop_name(Scanner *s) {
  size_t end = s->name_bytes;
  if (!end || --s->names[end - 1]) return;
  s->name_bytes = (uint32_t)name_start(s, end);
  memset(s->names + s->name_bytes, 0, end - s->name_bytes);
}

enum Match { NO_MATCH, OUTER_NAME, INNER_NAME };

static enum Match
saved_match(const Scanner *s, const TagName *name, bool prefix) {
  for (size_t end = s->name_bytes; end;) {
    size_t start = name_start(s, end);
    size_t size = s->names[end - 2];
    const uint8_t *bytes = s->names + start;
    if (
      prefix ? cut_from(name, bytes, size)
             : equal_label(&name->label, bytes, size)
    )
      return end == s->name_bytes ? INNER_NAME : OUTER_NAME;
    end = start;
  }
  return NO_MATCH;
}

static bool column_space(TSLexer *lexer) {
  if (lexer->lookahead != '&') {
    int32_t c = take_char(lexer);
    return space(c) || decode_error(c);
  }
  bool blank = read_reference(lexer, false).whitespace;
  if (lexer->lookahead == ';') advance(lexer);
  return blank;
}

static Context enclosing(const Scanner *s, const Lookahead *a) {
  return a->depth ? a->items[a->depth - 1].context : s->current;
}

static void close_openings(
  Scanner *s,
  Lookahead *a,
  const TagName *name,
  uint32_t ordinal
) {
  for (size_t i = 0; name->unfinished && i < a->depth; i++) {
    const TagName *open = &a->items[i].name;
    if (cut_from(name, open->label.bytes, open->label.size))
      s->owners.prefix_match = true;
  }
  size_t i = a->depth;
  while (i && !matches(&a->items[i - 1].name, name)) i--;
  bool other = name->tag == TAG_other;
  if (!i) {
    if (other) {
      if (
        ordinal != s->owners.owner / 2 &&
        saved_match(s, name, false) == NO_MATCH
      )
        return;
    } else if (!is_open(s, name->tag)) return;
  }
  uint32_t result = other ? 2 * ordinal : 0;
  while (a->depth > i) drop_opening(a, result);
  if (i) drop_opening(a, result | 1u);
}

static bool
add_opening(const Scanner *s, TSLexer *lexer, Lookahead *a, TagName *name) {
  enum Tag tag = name->tag;
  Context parent = enclosing(s, a);
  while (a->depth && omitted_before(parent, tag)) {
    drop_opening(a, 0);
    parent = enclosing(s, a);
  }
  enum Tag group = implied_group(parent, tag);
  if (group != TAG_COUNT) {
    TagName implied = {.tag = group};
    parent = context(parent, &implied, HTML);
    if (!push_opening(a, parent, &implied)) return false;
  }
  enum Space space = child_space(parent, name);
  TagTail tail = tag_tail(lexer, space == ANNOTATION);
  if (tail.html_encoding) space = INTEGRATION;
  if (space == HTML && (section_name(tag) || tags[tag].kind == VOID))
    return true;
  if (!push_opening(a, context(parent, name, space), name)) return false;
  if (space != HTML) {
    if (tail.self_closing) drop_opening(a, 0);
  } else if (tags[tag].kind != NORMAL) {
    uint8_t script = 0;
    raw_content(lexer, tag, &script, true, false);
    tag_tail(lexer, false);
    drop_opening(a, 0);
  }
  return true;
}

static bool collect_ends(Scanner *s, TSLexer *lexer, Lookahead *a) {
  uint32_t ordinal = s->owners.closing;
  do {
    Context parent = enclosing(s, a);
    bool columns = html_element(parent, TAG_colgroup);
    if (lexer->lookahead != '<') {
      if (!columns) advance(lexer);
      else if (!column_space(lexer)) drop_opening(a, 0);
      continue;
    }
    advance(lexer);
    if (lexer->lookahead == '!' || lexer->lookahead == '?') {
      skip_markup(lexer, parent.space != HTML);
      continue;
    }
    bool end = lexer->lookahead == '/';
    if (end) advance(lexer);
    if (!alpha(lexer->lookahead)) {
      if (end) skip_through_close(lexer);
      else if (columns && !undecoded(lexer)) drop_opening(a, 0);
      continue;
    }
    TagName name = {0};
    bool ok = read_tag_name(lexer, &name);
    if (ok && end) {
      ordinal += name.tag == TAG_other;
      close_openings(s, a, &name, ordinal);
      if (a->depth) tag_tail(lexer, false);
    } else if (ok) ok = add_opening(s, lexer, a, &name);
    ts_free(name.label.bytes);
    if (!ok) return false;
  } while (a->depth && !lexer->eof(lexer));
  return true;
}

static bool plan_owners(Scanner *s, TSLexer *lexer) {
  Lookahead a = {0};
  bool ok = collect_ends(s, lexer, &a);
  while (a.depth) drop_opening(&a, 0);
  if (ok) {
    if (lexer->log)
      lexer->log(lexer, "planned %u arbitrary openings", (unsigned)a.count);
    cache_ends(s, a.ends, a.count);
  }
  ts_free(a.items);
  ts_free(a.ends);
  return s->owners.size;
}
static bool next_owner(Scanner *s, TSLexer *lexer) {
  Owners *o = &s->owners;
  if (!o->repeat) {
    if (!o->size && !plan_owners(s, lexer)) return false;
    const char *p = s->owner_cache;
    uint64_t record = get_number(&p);
    uint32_t step = (uint32_t)(record >> 1);
    o->step = (step >> 1) ^ (0u - (step & 1));
    o->repeat = record & 1 ? (uint32_t)get_number(&p) + 2 : 1;
    o->size -= (uint16_t)(p - s->owner_cache);
    memmove(s->owner_cache, p, o->size);
  }
  o->previous += o->step;
  o->owner = o->previous;
  if (!--o->repeat) {
    o->step = 0;
    if (!o->size) o->previous = 0;
  }
  return true;
}

enum { FRAME_REPEATED = 11, FRAME_OWNER = 27 };
static uint64_t save_context(Context c, bool repeated) {
  return (uint64_t)c.tag |
    (uint64_t)c.space << 8 |
    (uint64_t)repeated << FRAME_REPEATED |
    (uint64_t)c.custom << 12 |
    (uint64_t)c.optional_end << 13 |
    (uint64_t)c.cells << 14 |
    (uint64_t)c.before << 15;
}
static Context restore_context(uint64_t frame) {
  uint8_t tag = (uint8_t)frame;
  return (
    Context
  ){.tag = tag < TAG_COUNT ? tag : TAG_other,
    .space = (frame >> 8) & 7,
    .custom = (frame >> 12) & 1,
    .optional_end = (frame >> 13) & 1,
    .cells = (frame >> 14) & 1,
    .before = (frame >> 15) & 4095};
}

static bool
begin_element(Scanner *s, TSLexer *lexer, const TagName *name, unsigned token) {
  enum Tag tag = name->tag;
  enum Space space = child_space(s->current, name);
  if (space == ANNOTATION && tag_tail(lexer, true).html_encoding)
    space = INTEGRATION;
  Context c = context(s->current, name, space);
  uint64_t parent = save_context(s->current, is_open(s, tag));
  s->frame = parent == save_context(c, true) ? 1 : parent << 1;
  if (space == HTML && section_name(tag)) s->frame = 0;
  if (tag == TAG_other && !save_name(s, &name->label)) {
    s->owners.depth++;
    s->prepare_owner = true;
  }
  s->current = c;
  s->open[tag / 8] |= 1u << (tag % 8);
  s->kind = (uint8_t)kind_for(c);
  if (space == HTML && tag == TAG_plaintext && !name->unfinished)
    s->plaintext = true;
  return emit(lexer, token);
}

static bool prepare_owner(Scanner *s, TSLexer *lexer) {
  Context child = s->current;
  if (s->frame != 1) s->current = restore_context(s->frame >> 1);
  uint32_t previous = s->owners.owner;
  bool ok = next_owner(s, lexer);
  s->current = child;
  if (!ok) return false;
  if (s->frame == 1) s->frame |= (uint64_t)(previous ^ s->owners.owner) << 1;
  else s->frame |= (uint64_t)previous << FRAME_OWNER << 1;
  s->prepare_owner = false;
  return true;
}

static bool finish_element(Scanner *s, TSLexer *lexer, unsigned result) {
  if (s->owners.depth && s->current.tag == TAG_other && result == MATCHED_END)
    s->owners.closing++;
  s->next = (Span){.token = result};
  return emit(lexer, BOUNDARY);
}

static bool open_element(Scanner *s, TSLexer *lexer) {
  unsigned token = s->kind;
  if (s->frame) {
    token = PUSH_0 + (s->frame & 7);
    s->frame >>= 3;
  } else s->kind = 0;
  return emit(lexer, token);
}

static bool restore_parent(Scanner *s, TSLexer *lexer) {
  unsigned tag = s->current.tag;
  bool same = s->frame & 1;
  uint64_t parent = s->frame >> 1;
  bool repeated = same || ((parent >> FRAME_REPEATED) & 1);
  if (!repeated) s->open[tag / 8] &= (uint8_t)~(1u << (tag % 8));
  if (tag == TAG_other) {
    if (!s->owners.depth) pop_name(s);
    else if (!--s->owners.depth) s->owners = (Owners){0};
    else
      s->owners.owner = same ? s->owners.owner ^ (uint32_t)parent
                             : (uint32_t)(parent >> FRAME_OWNER);
  }
  if (s->current.space == HTML && section_name((enum Tag)tag))
    s->current = context((Context){0}, &(TagName){.tag = TAG_html}, HTML);
  else if (same) s->current.cells = false;
  else s->current = restore_context(parent);
  s->frame = 0;
  return emit(lexer, RESTORE);
}

static bool unexpected(Scanner *s, TSLexer *lexer, bool end, bool prefix) {
  unsigned token = end ? STRAY_END : IGNORED_START;
  if (!prefix) return emit(lexer, token);
  s->next = (Span){.token = token};
  return emit(lexer, end ? STRAY_PREFIX : IGNORED_PREFIX);
}

static bool section(const bool *valid) {
  return valid[DOCTYPE_ABSENT] ||
    valid[IMPLY_HTML] ||
    valid[IMPLY_HEAD] ||
    valid[IMPLY_BODY];
}

static const enum Tag sections[] = {TAG_html, TAG_head, TAG_body};
static unsigned next_section(const bool *valid) {
  return valid[IMPLY_HTML] ? 0 : valid[IMPLY_HEAD] ? 1 : 2;
}

static bool
imply_section(Scanner *s, TSLexer *lexer, const bool *valid, bool prefix) {
  if (valid[DOCTYPE_ABSENT])
    return emit(lexer, prefix ? DOCTYPE_EOF : DOCTYPE_ABSENT);
  unsigned next = next_section(valid);
  TagName name = {.tag = sections[next]};
  return begin_element(s, lexer, &name, IMPLY_HTML + next);
}

static bool section_start_tag(
  Scanner *s,
  TSLexer *lexer,
  const bool *valid,
  const TagName *name
) {
  enum Tag tag = name->tag;
  bool after_head = valid[IMPLY_BODY];
  if (
    (tag == TAG_html && !valid[IMPLY_HTML]) || (tag == TAG_head && after_head)
  )
    return unexpected(s, lexer, false, name->unfinished);
  if (after_head && metadata(tag) && tag != TAG_base && tag != TAG_title)
    return begin_element(s, lexer, name, LATE_METADATA);
  unsigned next = next_section(valid);
  if (tag != sections[next]) return imply_section(s, lexer, valid, false);
  return begin_element(s, lexer, name, EXPLICIT_BEGIN_HTML + next);
}

static bool section_end_tag(
  Scanner *s,
  TSLexer *lexer,
  const bool *valid,
  const TagName *name
) {
  enum Tag tag = name->tag;
  bool after_head = valid[IMPLY_BODY];
  if (section_name(tag) && !(tag == TAG_head && after_head))
    return imply_section(s, lexer, valid, false);
  return unexpected(
    s,
    lexer,
    true,
    name->unfinished &&
      (extends_name(name, TAG_html) ||
        extends_name(name, TAG_body) ||
        (!after_head && extends_name(name, TAG_head)))
  );
}

static bool prefix_matches(const Scanner *s, const TagName *name) {
  if (
    s->owners.prefix_match ||
    saved_match(s, name, true) != NO_MATCH ||
    (html_element(s->current, TAG_head) && extends_name(name, TAG_body))
  )
    return true;
  for (unsigned i = 0; i < TAG_other; i++)
    if (is_open(s, (enum Tag)i) && extends_name(name, (enum Tag)i)) return true;
  return false;
}

static bool scan_start_tag(
  Scanner *s,
  TSLexer *lexer,
  const bool *valid,
  const TagName *name
) {
  if (section(valid)) return section_start_tag(s, lexer, valid, name);
  enum Tag tag = name->tag;
  Context c = s->current;
  if (omitted_before(c, tag)) return finish_element(s, lexer, FINISHED);
  if (child_space(c, name) == HTML && section_name(tag))
    return unexpected(s, lexer, false, name->unfinished);
  if (valid[MISSING_ROW]) {
    if (cell(tag) && !c.cells) {
      s->current.cells = true;
      return emit(lexer, name->unfinished ? MISSING_ROW_PREFIX : MISSING_ROW);
    }
    s->current.cells = cell(tag);
  }
  enum Tag group = implied_group(c, tag);
  if (group != TAG_COUNT)
    return begin_element(
      s,
      lexer,
      &(TagName){.tag = group},
      group == TAG_colgroup ? IMPLY_COLGROUP : IMPLY_TBODY
    );
  if (s->tail) {
    s->tail = false;
    bool prefix = name->unfinished && extends_section(name);
    s->next = (Span){prefix ? RESUMED_PREFIX : RESUMED_START, 1};
  }
  return begin_element(s, lexer, name, BEGIN);
}

static enum Match arbitrary_match(const Scanner *s, const TagName *name) {
  if (!s->owners.depth) return saved_match(s, name, false);
  if (s->owners.owner / 2 != s->owners.closing + 1) return NO_MATCH;
  return s->owners.owner & 1 ? INNER_NAME : OUTER_NAME;
}

static bool scan_end_tag(
  Scanner *s,
  TSLexer *lexer,
  const bool *valid,
  const TagName *name
) {
  if (section(valid)) return section_end_tag(s, lexer, valid, name);
  enum Tag tag = name->tag;
  Context c = s->current;
  if (valid[TAIL_END] && tag == TAG_html && is_open(s, TAG_html))
    return emit(lexer, TAIL_END);
  if (html_element(c, TAG_head) && tag == TAG_body)
    return finish_element(s, lexer, FINISHED);
  enum Match target = tag == TAG_other ? arbitrary_match(s, name)
    : is_open(s, tag)                  ? INNER_NAME
                                       : NO_MATCH;
  if (target != NO_MATCH) {
    bool match = tag == c.tag && target == INNER_NAME;
    return finish_element(
      s,
      lexer,
      match                ? MATCHED_END
        : c.optional_end   ? FINISHED
        : name->unfinished ? UNFINISHED_ELEMENT
                           : MISSING_END
    );
  }
  if (tag == TAG_other && s->owners.depth) s->owners.closing++;
  return unexpected(
    s,
    lexer,
    true,
    name->unfinished && prefix_matches(s, name)
  );
}

static bool scan_eof(Scanner *s, TSLexer *lexer, const bool *valid) {
  if (section(valid)) return imply_section(s, lexer, valid, true);
  if (valid[TAIL_END]) return emit(lexer, TAIL_END);
  return finish_element(
    s,
    lexer,
    s->current.optional_end ? FINISHED
      : s->plaintext        ? MISSING_END
                            : UNFINISHED_ELEMENT
  );
}

static bool
text_boundary(Scanner *s, TSLexer *lexer, const bool *valid, bool prefix) {
  if (section(valid)) return imply_section(s, lexer, valid, prefix);
  if (
    valid[BOUNDARY] &&
    (html_element(s->current, TAG_head) ||
      html_element(s->current, TAG_colgroup))
  )
    return finish_element(s, lexer, FINISHED);
  if (s->tail && valid[TAIL_TEXT]) {
    s->tail = false;
    if (prefix) s->next = (Span){.token = TAIL_TEXT};
    return emit(lexer, prefix ? TRAILING_PREFIX : TAIL_TEXT);
  }
  if (valid[MISSING_ROW]) s->current.cells = false;
  return false;
}

static bool scan_reference(Scanner *s, TSLexer *lexer, const bool *valid) {
  bool attribute = valid[ATTR_REFERENCE];
  Reference r = read_reference(lexer, attribute);
  if (!r.whitespace && text_boundary(s, lexer, valid, r.space_prefix))
    return true;
  if (!r.kind) return valid[LITERAL_AMP] && emit_here(lexer, LITERAL_AMP);
  unsigned begin = attribute ? ATTR_REFERENCE
    : valid[SPACE_REFERENCE] ? SPACE_REFERENCE
                             : DATA_REFERENCE;
  bool eof = lexer->eof(lexer), failed = undecoded(lexer);
  if (!r.length) {
    if (!failed) s->next = (Span){.token = r.kind};
    return emit(lexer, begin);
  }
  if (failed && r.extendable) {
    r.length = r.read;
    if (r.kind != REF_NAME) r.kind = REF_DIGITS;
  }
  return segment(
    s,
    lexer,
    begin,
    r.kind,
    r.length,
    eof && r.extendable ? SEMICOLON_EOF : 0,
    0
  );
}

static bool scan_structure(Scanner *s, TSLexer *lexer, const bool *valid) {
  if (!section(valid) && !valid[BOUNDARY] && !valid[UNFINISHED_OPEN])
    return false;
  if (lexer->eof(lexer)) return scan_eof(s, lexer, valid);
  if (lexer->lookahead != '<') return false;
  advance(lexer);
  if (lexer->lookahead == '!') return declaration_open(lexer, valid);
  if (lexer->lookahead == '?') return false;
  bool end = lexer->lookahead == '/';
  if (end) advance(lexer);
  if (alpha(lexer->lookahead)) {
    if (valid[DOCTYPE_ABSENT]) return emit(lexer, DOCTYPE_ABSENT);
    TagName name = {0};
    bool ok = read_tag_name(lexer, &name) &&
      (end ? scan_end_tag(s, lexer, valid, &name)
           : scan_start_tag(s, lexer, valid, &name));
    ts_free(name.label.bytes);
    return ok;
  }
  bool eof = lexer->eof(lexer);
  if (end && lexer->lookahead == '>') return emit(lexer, EMPTY_END_NAME);
  if (undecoded(lexer)) return !end && emit(lexer, UNDECODED_BEGIN);
  if (end && !eof) return emit(lexer, BAD_END_OPEN);
  if (text_boundary(s, lexer, valid, eof)) return true;
  if (end) return emit(lexer, UNFINISHED_END_OPEN);
  return emit(lexer, eof ? UNFINISHED_OPEN : INVALID_OPEN);
}

void *tree_sitter_html_external_scanner_create(void) {
  return ts_calloc(1, sizeof(Scanner));
}
void tree_sitter_html_external_scanner_destroy(void *payload) {
  ts_free(payload);
}

unsigned
tree_sitter_html_external_scanner_serialize(void *payload, char *buffer) {
  const Scanner *s = payload;
  if (!s) return 0;
  size_t n = s->owners.size ? offsetof(Scanner, owner_cache) + s->owners.size
    : s->remaining          ? offsetof(Scanner, owner_cache)
    : s->owners.depth       ? offsetof(Scanner, duplicate)
                            : offsetof(Scanner, names) + s->name_bytes;
  const char *bytes = payload;
  const uint32_t zero = 0;
  size_t width = sizeof(zero);
  while (n >= width && !memcmp(bytes + n - width, &zero, width)) n -= width;
  if (n) memcpy(buffer, bytes, n);
  return (unsigned)n;
}

void tree_sitter_html_external_scanner_deserialize(
  void *payload,
  const char *buffer,
  unsigned length
) {
  if (!payload) return;
  Scanner *s = payload;
  memset(s, 0, sizeof(*s));
  if (length && length <= sizeof(*s)) memcpy(s, buffer, length);
}

static bool next_span(Scanner *s, TSLexer *lexer) {
  Span span = s->next;
  bool problem = false;
  for (uint32_t i = 0; i < span.length; i++)
    problem |= char_problem(take_char(lexer)) != 0;
  s->next = s->following;
  s->following = (Span){0};
  if (span.token == FIRST_BAD_PI || span.token == BAD_PI)
    return emit_lexeme(s, lexer, span.token, span.length, problem);
  return emit_here(lexer, span.token);
}

static bool next_plan(Scanner *s, TSLexer *lexer) {
  if (s->remaining <= s->base && !plan_duplicates(s, lexer, false))
    return false;
  uint32_t index = --s->remaining - s->base;
  bool duplicate = s->duplicate[index / 8] & (1u << (index % 8));
  if (!s->remaining) memset(s->duplicate, 0, sizeof(s->duplicate));
  return emit(lexer, duplicate ? PLAN_DUPLICATE : PLAN_PLAIN);
}

static bool scan_solidus(Scanner *s, TSLexer *lexer, const bool *valid) {
  advance(lexer);
  lexer->mark_end(lexer);
  if (lexer->eof(lexer)) return emit(lexer, UNFINISHED_SOLIDUS);
  if (lexer->lookahead != '>')
    return emit(lexer, undecoded(lexer) ? UNFINISHED_SOLIDUS : LOOSE_SOLIDUS);
  if (valid[FOREIGN_SOLIDUS]) return emit(lexer, FOREIGN_SOLIDUS);
  if (valid[END_SOLIDUS]) return emit(lexer, END_SOLIDUS);
  return kind_for(s->current) != KIND_VOID && emit(lexer, SLASH_INVALID);
}

static bool scan_token(Scanner *s, TSLexer *lexer, const bool *valid) {
  lexer->mark_end(lexer);
  if (s->prepare_owner && !prepare_owner(s, lexer)) return false;
  if (s->kind) return open_element(s, lexer);
  if (valid[RESTORE]) return restore_parent(s, lexer);
  for (unsigned i = POP_0; i <= POP_7; i++) {
    if (valid[i]) {
      s->frame = (s->frame << 3) | (i - POP_0);
      return emit(lexer, i);
    }
  }
  if (s->splitting) return next_part(s, lexer);
  if (s->next.token) return next_span(s, lexer);
  if (valid[TAIL_BEGIN]) {
    s->tail = true;
    return emit(lexer, TAIL_BEGIN);
  }
  if (valid[EMPTY_BOUNDARY]) {
    s->next = (Span){.token = FINISHED};
    return emit(lexer, EMPTY_BOUNDARY);
  }
  if (valid[ATTRIBUTES_BEGIN])
    return plan_duplicates(s, lexer, true) && emit(lexer, ATTRIBUTES_BEGIN);
  if (s->remaining) return next_plan(s, lexer);
  if (
    valid[TAG_FULL_NAME] ||
    ((valid[ATTR_FULL_NAME] || valid[ATTR_GAP]) &&
      !valid[BARE_TEXT] &&
      !valid[HAS_ASSIGNMENT] &&
      !name_end(lexer))
  )
    return scan_name(s, lexer, valid);
  if (valid[BARE_BEGIN] && !word_end(lexer) && !is_quote(lexer->lookahead))
    return emit(lexer, BARE_BEGIN);
  if (tag_close(lexer)) {
    const unsigned missing[][2] = {
      {DOCTYPE_NAME_ABSENT, DOCTYPE_NAME_EOF},
      {ID_MISSING, ID_EOF},
      {ID_QUOTE_ABSENT, ID_QUOTE_EOF},
      {VALUE_ABSENT, VALUE_EOF}
    };
    for (size_t i = 0; i < sizeof(missing) / sizeof(*missing); i++)
      if (valid[missing[i][0]])
        return emit(lexer, missing[i][lexer->eof(lexer) ? 1 : 0]);
  }
  if (valid[CDATA_BEGIN]) return scan_cdata(s, lexer);
  if (valid[COMMENT_BEGIN] || valid[COMMENT_RESUME])
    return scan_comment(s, lexer, valid[COMMENT_BEGIN]);
  if (valid[PI_BEGIN]) return scan_pi(s, lexer, valid[PI_GAP]);
  if (
    (valid[LOOSE_SOLIDUS] || valid[SLASH_INVALID] || valid[END_SOLIDUS]) &&
    !valid[BARE_TEXT] &&
    lexer->lookahead == '/'
  )
    return scan_solidus(s, lexer, valid);
  if (
    lexer->lookahead == '&' &&
    (valid[DATA_REFERENCE] || valid[ATTR_REFERENCE] || valid[SPACE_REFERENCE])
  )
    return scan_reference(s, lexer, valid);
  if (lexer->eof(lexer)) {
    const unsigned ends[] =
      {BOGUS_EOF, PI_EOF, QUOTE_EOF, SEMICOLON_EOF, TAG_EOF};
    for (size_t i = 0; i < sizeof(ends) / sizeof(*ends); i++)
      if (valid[ends[i]]) return emit(lexer, ends[i]);
  }
  if (valid[BOGUS_PI]) return bogus_pi_target(s, lexer);
  if (valid[HAS_ASSIGNMENT]) {
    spaces(lexer);
    return lexer->lookahead == '=' && emit(lexer, HAS_ASSIGNMENT);
  }
  bool eof = lexer->eof(lexer);
  bool taken = lead_surrogate(lexer->lookahead);
  int32_t c = taken ? take_char(lexer) : lexer->lookahead;
  unsigned problem = eof ? 0 : char_problem(c);
  if (valid[SEMICOLON_ABSENT] && c != ';' && problem != DECODE_ERROR)
    return emit(lexer, SEMICOLON_ABSENT);
  if (
    valid[DOCTYPE_NAME] ||
    valid[DOCTYPE_JUNK] ||
    valid[DOCTYPE_UNQUOTED] ||
    valid[DOCTYPE_TRAILING]
  ) {
    if (space(c) || c == '>') return false;
    if (!taken) advance(lexer);
    return scan_doctype(s, lexer, valid, c);
  }
  if (
    !eof &&
    !space(c) &&
    problem != DECODE_ERROR &&
    c != '<' &&
    text_boundary(s, lexer, valid, false)
  )
    return true;
  if (problem && valid[problem]) {
    if (!taken) advance(lexer);
    return problem_run(lexer, problem);
  }
  if (valid[BARE_INVALID] && bad_bare(c)) {
    do {
      advance(lexer);
    } while (bad_bare(lexer->lookahead));
    return emit_here(lexer, BARE_INVALID);
  }
  for (unsigned token = DATA_TEXT; token <= ID_SINGLE_TEXT; token++) {
    if (valid[token] && text_char(c, token)) {
      if (!taken) advance(lexer);
      return text_run(s, lexer, token, c);
    }
  }
  if (valid[RAW_TEXT]) {
    enum RawResult result =
      raw_content(lexer, (enum Tag)s->current.tag, &s->script, false, taken);
    if (result == MORE_TEXT) return emit(lexer, RAW_TEXT);
    if (result == RAW_END) return finish_element(s, lexer, MATCHED_END);
    if (s->script) return emit(lexer, SCRIPT_EOF);
  }
  return !taken && scan_structure(s, lexer, valid);
}
bool tree_sitter_html_external_scanner_scan(
  void *payload,
  TSLexer *lexer,
  const bool *valid
) {
  Scanner *s = payload;
  if (!s || valid[ERROR_SENTINEL]) return false;
  bool found = scan_token(s, lexer, valid);
  if (lexer->lookahead >= 128) advance(lexer);
  return found;
}
