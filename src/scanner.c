#include "entities.h"
#include "tokens.h"
#include "tree_sitter/parser.h"
#include "tree_sitter/alloc.h"
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

static bool space(int32_t c) {
  return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f';
}
static bool is_quote(int32_t c) {
  return c == '"' || c == '\'';
}
static int32_t normalized(int32_t c) {
  return c <= 0 || (c >= 0xd800 && c <= 0xdfff) ? 0xfffd : c;
}
static bool alpha(int32_t c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}
static int32_t fold(int32_t c) {
  return c >= 'A' && c <= 'Z' ? c + 'a' - 'A' : c;
}
static void advance(TSLexer *lexer) {
  lexer->advance(lexer, false);
}
static void spaces(TSLexer *lexer) {
  while (space(lexer->lookahead)) advance(lexer);
}

static bool tag_end(int32_t c) {
  return space(c) || c == '/' || c == '>';
}
static bool appropriate_name(TSLexer *lexer, enum Tag tag) {
  const char *expected = tags[tag].name;
  size_t i = 0;
  bool equal = true;
  while (alpha(lexer->lookahead)) {
    if (equal && expected[i] && fold(lexer->lookahead) == expected[i]) i++;
    else equal = false;
    advance(lexer);
  }
  return equal && !expected[i] && tag_end(lexer->lookahead);
}

enum { WINDOW_BYTES = 128, WINDOW_BITS = WINDOW_BYTES * 8 };
enum Stage { IDLE, PUSHING, POPPING };
enum ElementSpace { HTML_SPACE, FOREIGN_SPACE, FOREIGN_SCOPE_BOUNDARY };
enum TemplateMode {
  NO_TEMPLATE,
  TEMPLATE_INITIAL,
  TEMPLATE_BODY,
  TEMPLATE_TABLE,
  TEMPLATE_COLUMNS,
  TEMPLATE_GROUP,
  TEMPLATE_ROW,
  TEMPLATE_MODE_COUNT
};
enum {
  TAG_BITS = 8,
  FRAME_BITS = TAG_BITS + 2,
  TAG_BYTES = (TAG_other + 7) / 8
};
typedef struct {
  uint64_t frame;
  uint16_t kind, fallback, save;
  uint8_t stage, end_id, scope_digit, following_start;
  bool matches_other, prepare_owner;
} Label;
typedef struct OwnerScan OwnerScan;
enum { OWNER_BYTES = TREE_SITTER_SERIALIZATION_BUFFER_SIZE };
typedef struct {
  uint32_t closing, owner, previous, step, repeat;
  uint16_t size, offset;
} Owners;
typedef struct {
  Owners owners;
  OwnerScan *planning;
  Label label;
  uint64_t open[TAG_other];
  uint32_t end_depth[END_ANY + 1], arbitrary_depth;
  uint8_t foreign[TAG_other], present[TAG_BYTES], region, html_end;
  uint16_t scope;
  uint8_t script, template_mode;
  bool ignore_select, frameset_root, form_pointer, frameset_disallowed;
  uint32_t span_length, name_remaining;
  uint8_t name_active;
  uint8_t span_token, following_token, following_length;
  uint32_t remaining;
  uint32_t base;
  uint8_t duplicate[WINDOW_BYTES];
  char owner_cache[OWNER_BYTES];
} Scanner;

typedef struct {
  size_t offset, length;
  uint32_t index;
  const int32_t *text;
} Name;
typedef struct {
  int32_t *text;
  size_t length, capacity;
  Name *names;
  size_t count, name_capacity;
} Attributes;

static void *grow(void *p, size_t *capacity, size_t width) {
  if (*capacity > SIZE_MAX / 2 / width) return NULL;
  size_t size = *capacity ? *capacity * 2 : 16;
  void *result = ts_realloc(p, size * width);
  if (result) *capacity = size;
  return result;
}

// A live spelling costs up to two bytes for foreign state and four more
// when it can also carry a five-byte HTML scope.
enum {
  MAX_STATE_PREFIX = 6 +
  TAG_BYTES +
  TAG_other * 2 +
  HTML_OPEN_TAGS * 4 +
  (END_ANY + 1) * 5 +
  26
};
typedef char ScannerStateFits
  [TAG_COUNT < UINT8_MAX &&
        MAX_STATE_PREFIX + 24 <= TREE_SITTER_SERIALIZATION_BUFFER_SIZE &&
        MAX_STATE_PREFIX + WINDOW_BYTES + 9 <=
          TREE_SITTER_SERIALIZATION_BUFFER_SIZE
      ? 1
      : -1];

static bool read_name(Attributes *a, TSLexer *lexer) {
  size_t offset = a->length;
  while (
    !lexer->eof(lexer) &&
    !tag_end(lexer->lookahead) &&
    (lexer->lookahead != '=' || a->length == offset)
  ) {
    if (a->length == a->capacity) {
      void *p = grow(a->text, &a->capacity, sizeof(*a->text));
      if (!p) return false;
      a->text = p;
    }
    a->text[a->length++] = fold(normalized(lexer->lookahead));
    advance(lexer);
  }
  if (a->count == a->name_capacity) {
    void *p = grow(a->names, &a->name_capacity, sizeof(*a->names));
    if (!p) return false;
    a->names = p;
  }
  a->names[a->count] =
    (Name){offset, a->length - offset, (uint32_t)a->count, NULL};
  a->count++;
  return true;
}

static void skip_value(TSLexer *lexer) {
  advance(lexer);
  spaces(lexer);
  int32_t quote = lexer->lookahead;
  if (is_quote(quote)) {
    advance(lexer);
    while (!lexer->eof(lexer) && lexer->lookahead != quote) advance(lexer);
    if (!lexer->eof(lexer)) advance(lexer);
  } else {
    while (
      !lexer->eof(lexer) && !space(lexer->lookahead) && lexer->lookahead != '>'
    )
      advance(lexer);
  }
}

static bool next_attribute(TSLexer *lexer) {
  spaces(lexer);
  while (lexer->lookahead == '/') {
    advance(lexer);
    spaces(lexer);
  }
  return !lexer->eof(lexer) && lexer->lookahead != '>';
}

static bool collect_attributes(Attributes *a, TSLexer *lexer, uint32_t limit) {
  while (a->count < limit && next_attribute(lexer)) {
    if (!read_name(a, lexer)) return false;
    spaces(lexer);
    if (lexer->lookahead == '=') skip_value(lexer);
  }
  return true;
}

static bool same_name(const Name *a, const Name *b) {
  return a->length == b->length &&
    !memcmp(a->text, b->text, a->length * sizeof(*a->text));
}
static int compare_names(const void *left, const void *right) {
  const Name *a = left, *b = right;
  if (a->length != b->length) return a->length < b->length ? -1 : 1;
  int order = memcmp(a->text, b->text, a->length * sizeof(*a->text));
  if (order) return order;
  return (a->index > b->index) - (a->index < b->index);
}

static bool plan(Scanner *s, TSLexer *lexer, bool first) {
  Attributes a = {0};
  bool ok = collect_attributes(&a, lexer, first ? UINT32_MAX : s->remaining);
  if (ok && a.count > 1) {
    for (size_t i = 0; i < a.count; i++)
      a.names[i].text = a.text + a.names[i].offset;
    qsort(a.names, a.count, sizeof(*a.names), compare_names);
    if (first) {
      s->remaining = 0;
      for (size_t i = 1; i < a.count; i++) {
        if (
          same_name(&a.names[i - 1], &a.names[i]) &&
          a.names[i].index >= s->remaining
        )
          s->remaining = a.names[i].index + 1;
      }
    }
    s->base = s->remaining > WINDOW_BITS ? s->remaining - WINDOW_BITS : 0;
    memset(s->duplicate, 0, sizeof(s->duplicate));
    for (size_t i = 1; i < a.count; i++) {
      uint32_t pos = a.names[i].index;
      if (
        pos >= s->base &&
        pos < s->remaining &&
        same_name(&a.names[i - 1], &a.names[i])
      ) {
        pos -= s->base;
        s->duplicate[pos / 8] |= (uint8_t)(1u << (pos % 8));
      }
    }
  } else {
    if (first) s->remaining = 0;
    s->base = 0;
    memset(s->duplicate, 0, sizeof(s->duplicate));
  }
  ts_free(a.names);
  ts_free(a.text);
  return ok;
}

static bool emit(TSLexer *lexer, unsigned symbol) {
  lexer->result_symbol = (TSSymbol)symbol;
  return true;
}

static bool alnum_ascii(int32_t c) {
  return alpha(c) || (c >= '0' && c <= '9');
}

static bool has_entity(const char *name, size_t length) {
  size_t lo = 0, hi = sizeof(entities) / sizeof(*entities);
  while (lo < hi) {
    size_t mid = lo + (hi - lo) / 2;
    int cmp = strncmp(name, entities[mid], length);
    if (!cmp) return true;
    if (cmp < 0) hi = mid;
    else lo = mid + 1;
  }
  return false;
}

static bool space_entity(const char *name, size_t length) {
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

static unsigned number_kind(uint32_t value, bool extendable) {
  if (!value) return extendable ? REF_NULL_PREFIX : REF_NULL;
  if (value > 0x10ffff) return REF_LARGE;
  if (value >= 0xd800 && value <= 0xdfff)
    return extendable ? REF_SURROGATE_PREFIX : REF_SURROGATE;
  if ((value >= 0xfdd0 && value <= 0xfdef) || (value & 0xffff) >= 0xfffe)
    return extendable ? REF_NONCHARACTER_PREFIX : REF_NONCHARACTER;
  if (
    (value < 32 && value != 9 && value != 10 && value != 12) ||
    (value >= 127 && value <= 159)
  )
    return extendable ? REF_CONTROL_PREFIX : REF_CONTROL;
  return REF_DIGITS;
}

static bool scan_reference(Scanner *s, TSLexer *lexer, const bool *valid) {
  advance(lexer);
  uint32_t length = 0;
  unsigned kind;
  unsigned following_token = 0;
  bool whitespace = false;
  if (lexer->lookahead == '#') {
    ReferenceNumber number = reference_number(lexer);
    length = number.length;
    whitespace = length && number.value <= 32 && space((int32_t)number.value);
    if (valid[DOCTYPE_EOF] && lexer->eof(lexer) && !whitespace) {
      const unsigned blanks[] = {'\t', '\n', '\f', '\r', ' '};
      for (size_t i = 0; i < sizeof(blanks) / sizeof(*blanks); i++)
        if (number.value == blanks[i] / number.radix)
          return emit(lexer, DOCTYPE_EOF);
    }
    bool extendable =
      lexer->eof(lexer) && number.value <= 0x10ffff / number.radix;
    kind = length         ? number_kind(number.value, extendable)
      : lexer->eof(lexer) ? DIGITS_EOF
                          : DIGITS_ABSENT;
  } else {
    char prefix[40] = {0};
    uint32_t legacy = 0;
    int32_t following = 0;
    while (alnum_ascii(lexer->lookahead)) {
      if (legacy == length) following = lexer->lookahead;
      if (length < sizeof(prefix) - 2) {
        prefix[length] = (char)lexer->lookahead;
        prefix[length + 1] = '\0';
        if (has_entity(prefix, length + 2)) legacy = length + 1;
      }
      advance(lexer);
      length++;
    }
    if (
      valid[DOCTYPE_EOF] &&
      lexer->eof(lexer) &&
      length < sizeof(prefix) &&
      space_entity(prefix, length)
    )
      return emit(lexer, DOCTYPE_EOF);
    if (!length) return false;
    if (legacy == length) following = lexer->lookahead;
    bool complete = false;
    if (length < sizeof(prefix) - 1 && lexer->lookahead == ';') {
      prefix[length] = ';';
      prefix[length + 1] = '\0';
      complete = has_entity(prefix, length + 2);
      whitespace = space_entity(prefix, length + 2);
    }
    if (complete) kind = REF_NAME;
    else if (legacy) {
      if (valid[ATTR_REFERENCE] && (alnum_ascii(following) || following == '='))
        return false;
      if (
        legacy < length &&
        length <= sizeof(prefix) - 2 &&
        lexer->eof(lexer) &&
        has_entity(prefix, length)
      )
        following_token = SEMICOLON_EOF;
      kind = REF_NAME;
      length = legacy;
    } else if (lexer->lookahead == ';') kind = REF_UNKNOWN;
    else return false;
  }
  unsigned begin = valid[ATTR_REFERENCE]       ? ATTR_REFERENCE
    : whitespace && valid[SPACE_REFERENCE]     ? SPACE_REFERENCE
    : !whitespace && valid[TABLE_REFERENCE]    ? TABLE_REFERENCE
    : !whitespace && valid[FRAMESET_REFERENCE] ? FRAMESET_REFERENCE
                                               : DATA_REFERENCE;
  if (!valid[begin]) return false;
  if (!whitespace && valid[DATA_TEXT]) s->frameset_disallowed = true;
  s->span_length = length;
  s->span_token = (uint8_t)kind;
  s->following_token = (uint8_t)following_token;
  return emit(lexer, begin);
}

static bool segment(
  Scanner *s,
  TSLexer *lexer,
  unsigned begin,
  unsigned body,
  uint32_t size,
  unsigned terminal,
  unsigned delimiter_length
) {
  s->span_token = (uint8_t)(size ? body : terminal);
  s->span_length = size ? size : delimiter_length;
  s->following_token = size ? (uint8_t)terminal : 0;
  s->following_length = size ? (uint8_t)delimiter_length : 0;
  return emit(lexer, begin);
}

static bool bad_input(TSLexer *lexer);

static bool scan_comment(Scanner *s, TSLexer *lexer, bool initial) {
  unsigned begin = initial ? COMMENT_BEGIN : COMMENT_RESUME;
  uint32_t tail = 0, length = 0;
  while (!lexer->eof(lexer)) {
    if (bad_input(lexer))
      return segment(s, lexer, begin, COMMENT_CONTENT, length, 0, 0);
    int32_t c = lexer->lookahead;
    tail = (tail << 8) | (uint32_t)(c > 0 && c < 128 ? c : 0);
    advance(lexer);
    length++;
    if (
      initial &&
      ((length == 1 && tail == '>') || (length == 2 && tail == 0x2d3e))
    )
      return segment(
        s,
        lexer,
        begin,
        COMMENT_CONTENT,
        0,
        COMMENT_ABRUPT,
        length
      );
    if ((tail & 0xffffff) == 0x2d2d3e)
      return segment(
        s,
        lexer,
        begin,
        COMMENT_CONTENT,
        length - 3,
        COMMENT_END,
        3
      );
    if (tail == 0x2d2d213e)
      return segment(
        s,
        lexer,
        begin,
        COMMENT_CONTENT,
        length - 4,
        COMMENT_INCORRECT,
        4
      );
    if (tail == 0x3c212d2d && !lexer->eof(lexer) && lexer->lookahead != '>') {
      unsigned extra = 0;
      while (extra < 2 && lexer->lookahead == '-') {
        advance(lexer);
        extra++;
      }
      if (lexer->lookahead == '!') advance(lexer);
      // Leave both closing hyphens for --> or --!> when the markers overlap.
      unsigned marker = lexer->lookahead == '>' ? 2 + extra : 4;
      return segment(
        s,
        lexer,
        begin,
        COMMENT_CONTENT,
        length - 4,
        COMMENT_NESTED,
        marker
      );
    }
  }
  return segment(s, lexer, begin, COMMENT_CONTENT, length, COMMENT_EOF, 0);
}

static bool scan_pi(Scanner *s, TSLexer *lexer, unsigned begin) {
  uint32_t n = 0;
  bool question = false;
  while (!lexer->eof(lexer) && lexer->lookahead != '>') {
    if (lexer->lookahead != 0 && bad_input(lexer))
      return segment(s, lexer, begin, PI_DATA, n, 0, 0);
    question = lexer->lookahead == '?';
    advance(lexer);
    n++;
  }
  if (lexer->eof(lexer)) return segment(s, lexer, begin, PI_DATA, n, PI_EOF, 0);
  return segment(
    s,
    lexer,
    begin,
    PI_DATA,
    n - (unsigned)question,
    question ? PI_LONG_END : PI_SHORT_END,
    question ? 2 : 1
  );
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
    case TAG_table:
    case TAG_ul:
      return true;
    default:
      return false;
  }
}
static bool
omitted_before(enum Tag current, enum Tag next, bool closing, bool eof) {
  if (closing && current == next) return false;
  switch (current) {
    case TAG_li:
      return eof || closing || next == TAG_li;
    case TAG_dt:
    case TAG_dd:
      return (!closing && (next == TAG_dt || next == TAG_dd)) ||
        ((eof || closing) && current == TAG_dd);
    case TAG_p:
      return eof || closing || closes_p(next);
    case TAG_rt:
    case TAG_rp:
      return eof || closing || next == TAG_rt || next == TAG_rp;
    case TAG_option:
      return eof ||
        closing ||
        next == TAG_option ||
        next == TAG_optgroup ||
        next == TAG_hr;
    case TAG_optgroup:
      return eof || closing || next == TAG_optgroup || next == TAG_hr;
    case TAG_thead:
      return !closing && (next == TAG_tbody || next == TAG_tfoot);
    case TAG_tbody:
      return eof || closing || next == TAG_tbody || next == TAG_tfoot;
    case TAG_tfoot:
      return eof || closing;
    case TAG_tr:
      return eof || closing || next == TAG_tr;
    case TAG_td:
    case TAG_th:
      return eof ||
        closing ||
        next == TAG_td ||
        next == TAG_th ||
        next == TAG_tr;
    case TAG_head:
      return eof || closing || next == TAG_body;
    case TAG_caption:
      return closing ||
        eof ||
        next == TAG_caption ||
        next == TAG_col ||
        next == TAG_colgroup ||
        next == TAG_thead ||
        next == TAG_tbody ||
        next == TAG_tfoot ||
        next == TAG_tr ||
        next == TAG_td ||
        next == TAG_th;
    case TAG_colgroup:
      return eof || closing || (next != TAG_col && next != TAG_template);
    case TAG_html:
    case TAG_body:
      return eof || closing;
    default:
      return false;
  }
}

typedef struct {
  uint8_t local[32], *overflow;
  size_t size, capacity;
  enum Tag tag;
  bool hyphen;
} TagName;

static const uint8_t *label_bytes(const TagName *name) {
  return name->overflow ? name->overflow : name->local;
}

static bool read_label(TSLexer *lexer, TagName *name) {
  name->capacity = sizeof(name->local);
  while (!lexer->eof(lexer) && !tag_end(lexer->lookahead)) {
    uint32_t c = (uint32_t)fold(normalized(lexer->lookahead));
    size_t width = c < 128 ? 1 : 4;
    if (name->size > UINT32_MAX - width) return false;
    if (name->size + width > name->capacity) {
      uint8_t *p = grow(name->overflow, &name->capacity, 1);
      if (!p) return false;
      if (!name->overflow) memcpy(p, name->local, name->size);
      name->overflow = p;
    }
    uint8_t *out = (name->overflow ? name->overflow : name->local) + name->size;
    if (c >= 128) {
      *out++ = 128;
      *out++ = (uint8_t)(c >> 16);
      *out++ = (uint8_t)(c >> 8);
    }
    *out = (uint8_t)c;
    name->size += width;
    if (c == '-') name->hyphen = true;
    advance(lexer);
  }
  if (!name->size) return false;
  name->tag = TAG_other;
  const uint8_t *bytes = label_bytes(name);
  for (unsigned i = 0; i < TAG_other; i++) {
    const char *known = tags[i].name;
    if (
      bytes[0] == (uint8_t)*known &&
      name->size == strlen(known) &&
      !memcmp(bytes, known, name->size)
    ) {
      name->tag = (enum Tag)i;
      break;
    }
  }
  return true;
}
typedef struct {
  uint8_t *name;
  size_t size, previous;
  uint32_t index, hash;
  uint64_t scope;
} OpenName;
struct OwnerScan {
  OpenName *open;
  size_t *heads;
  size_t depth, open_capacity;
  uint32_t *ends;
  size_t count, capacity;
  uint32_t inherited;
  bool failed;
};

static uint32_t name_hash(const TagName *name) {
  uint32_t hash = UINT32_C(2166136261);
  const uint8_t *bytes = label_bytes(name);
  for (size_t i = 0; i < name->size; i++)
    hash = (hash ^ bytes[i]) * UINT32_C(16777619);
  return hash;
}
static bool same_open(const OpenName *open, const TagName *name) {
  return open->size == name->size &&
    !memcmp(open->name, label_bytes(name), name->size);
}

static uint64_t end_scope(const Scanner *s, enum Tag tag, bool foreign) {
  enum EndScope rule = foreign ? END_FOREIGN : tags[tag].end_scope;
  return ((uint64_t)s->end_depth[rule] + 1) * 2 + foreign;
}

static bool in_end_scope(const Scanner *s, enum Tag tag, uint64_t saved) {
  return saved == end_scope(s, tag, (saved & 1) != 0);
}

static void set_open(Scanner *s, enum Tag tag, bool html, uint64_t value) {
  if (html) s->open[tag] = value;
  else s->foreign[tag] = (uint8_t)value;
  uint8_t bit = (uint8_t)(1u << (tag % 8));
  if (s->open[tag] || s->foreign[tag]) s->present[tag / 8] |= bit;
  else s->present[tag / 8] &= (uint8_t)~bit;
}

// A contiguous foreign subtree needs an ID distinct from every live name.
// Overwritten entries and the enclosing region return on the grammar stack.
static uint8_t new_foreign_region(const Scanner *s) {
  bool used[UINT8_MAX + 1] = {false};
  for (unsigned i = 0; i < TAG_other; i++) used[s->foreign[i]] = true;
  unsigned id = 1;
  while (used[id]) id++;
  return (uint8_t)id;
}

static uint64_t enter_region(Scanner *s, bool html, uint64_t previous) {
  if (html == (s->region == 0)) return previous * 2;
  uint8_t parent = s->region;
  s->region = html ? 0 : new_foreign_region(s);
  return (previous * 256 + parent) * 2 + 1;
}

static uint64_t leave_region(Scanner *s, uint64_t saved) {
  if (!(saved & 1)) return saved / 2;
  s->region = (uint8_t)(saved / 2);
  return saved / 512;
}

static bool track_open(OwnerScan *plan, const TagName *name, uint64_t scope) {
  if (plan->depth == plan->open_capacity) {
    size_t capacity = plan->open_capacity;
    void *p = grow(plan->open, &capacity, sizeof(*plan->open));
    if (!p) return false;
    plan->open = p;
    size_t *heads = ts_calloc(capacity, sizeof(*heads));
    if (!heads) return false;
    for (size_t i = 0; i < plan->depth; i++) {
      OpenName *open = &plan->open[i];
      size_t *head = &heads[open->hash & (capacity - 1)];
      open->previous = *head;
      *head = i + 1;
    }
    ts_free(plan->heads);
    plan->heads = heads;
    plan->open_capacity = capacity;
  }
  if (plan->count == plan->capacity) {
    void *p = grow(plan->ends, &plan->capacity, sizeof(*plan->ends));
    if (!p) return false;
    plan->ends = p;
  }
  uint8_t *copy = ts_malloc(name->size);
  if (!copy) return false;
  memcpy(copy, label_bytes(name), name->size);
  uint32_t hash = name_hash(name);
  size_t *head = &plan->heads[hash & (plan->open_capacity - 1)];
  plan->open[plan->depth] =
    (OpenName){copy, name->size, *head, (uint32_t)plan->count++, hash, scope};
  *head = ++plan->depth;
  return true;
}

static bool closes_arbitrary(const Scanner *s, const TagName *name) {
  uint32_t next = s->owners.closing + 1;
  const OwnerScan *plan = s->planning;
  if (!plan) return next == s->owners.owner / 2;
  if (next == plan->inherited / 2) return true;
  uint32_t hash = name_hash(name);
  for (
    size_t i = plan->heads[hash & (plan->open_capacity - 1)]; i;
    i = plan->open[i - 1].previous
  ) {
    const OpenName *open = &plan->open[i - 1];
    if (open->hash == hash && same_open(open, name))
      return in_end_scope(s, TAG_other, open->scope);
  }
  return false;
}

static bool next_owner(Scanner *s, TSLexer *lexer);

static bool spelled(const TagName *name, const char *s) {
  return name->tag == TAG_other &&
    name->size == strlen(s) &&
    !memcmp(label_bytes(name), s, name->size);
}
static bool custom_name(const TagName *name) {
  if (!name->hyphen) return false;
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
// Only &sol; and &plus; can occur in the attribute keywords being matched.
static int32_t attribute_character(TSLexer *lexer) {
  int32_t c = lexer->lookahead;
  advance(lexer);
  if (c != '&') return fold(c);
  if (lexer->lookahead == '#') {
    ReferenceNumber number = reference_number(lexer);
    if (lexer->lookahead == ';') advance(lexer);
    return number.length && number.value <= 127 ? fold((int32_t)number.value)
                                                : -1;
  }
  const char *name = lexer->lookahead == 's' ? "sol;" : "plus;";
  for (const char *p = name; *p; p++) {
    if (lexer->lookahead != *p) return -1;
    advance(lexer);
  }
  return name[0] == 's' ? '/' : '+';
}

static bool
attribute_value_matches(TSLexer *lexer, const char *first, const char *second) {
  if (lexer->lookahead != '=') return false;
  advance(lexer);
  spaces(lexer);
  int32_t quote = lexer->lookahead;
  if (is_quote(quote)) advance(lexer);
  else quote = 0;
  while (
    !lexer->eof(lexer) &&
    (quote ? lexer->lookahead != quote
           : !space(lexer->lookahead) && lexer->lookahead != '>')
  ) {
    int32_t c = attribute_character(lexer);
    first = first && *first && *first == c ? first + 1 : NULL;
    second = second && *second && *second == c ? second + 1 : NULL;
    if (!first && !second) return false;
  }
  return (first && !*first) || (second && !*second);
}

enum TagCondition { HTML_ENCODING, FONT_BREAKOUT, HIDDEN_INPUT, COMPLETE_TAG };
static bool tag_matches(TSLexer *lexer, enum TagCondition condition) {
  while (next_attribute(lexer)) {
    char attr[9] = {0};
    unsigned i = 0;
    do {
      int32_t c = fold(lexer->lookahead);
      if (i < sizeof(attr) - 1) attr[i++] = c > 0 && c < 128 ? (char)c : 1;
      else attr[0] = 1;
      advance(lexer);
    } while (
      !lexer->eof(lexer) &&
      !tag_end(lexer->lookahead) &&
      lexer->lookahead != '='
    );
    spaces(lexer);
    if (condition == HTML_ENCODING && !strcmp(attr, "encoding"))
      return attribute_value_matches(
        lexer,
        "text/html",
        "application/xhtml+xml"
      );
    if (condition == HIDDEN_INPUT && !strcmp(attr, "type"))
      return attribute_value_matches(lexer, "hidden", NULL);
    if (
      condition == FONT_BREAKOUT &&
      (!strcmp(attr, "color") || !strcmp(attr, "size") || !strcmp(attr, "face"))
    )
      return true;
    if (lexer->lookahead == '=') skip_value(lexer);
  }
  return condition == COMPLETE_TAG && lexer->lookahead == '>';
}

static unsigned
element_kind(const TagName *name, unsigned context, TSLexer *lexer) {
  if (context == BEGIN_SVG || (context == BEGIN_HTML && name->tag == TAG_svg)) {
    if (
      spelled(name, "foreignobject") ||
      spelled(name, "desc") ||
      name->tag == TAG_title
    )
      return KIND_HTML_INTEGRATION;
    return KIND_SVG;
  }
  if (
    context == BEGIN_MATH || (context == BEGIN_HTML && name->tag == TAG_math)
  ) {
    if (
      spelled(name, "mi") ||
      spelled(name, "mo") ||
      spelled(name, "mn") ||
      spelled(name, "ms") ||
      spelled(name, "mtext")
    )
      return KIND_MATH_TEXT;
    if (spelled(name, "annotation-xml"))
      return tag_matches(lexer, HTML_ENCODING) ? KIND_HTML_INTEGRATION
                                               : KIND_ANNOTATION;
    return KIND_MATH;
  }
  if (name->tag == TAG_frameset) return KIND_FRAMESET;
  if (name->tag >= TAG_h1 && name->tag <= TAG_h6) return KIND_HEADING;
  if (name->tag == TAG_table) return KIND_TABLE;
  if (name->tag == TAG_template) return KIND_TEMPLATE;
  return tags[name->tag].token;
}

enum Scope {
  LIST_ITEM = 1,
  DEFINITION = 2,
  PARAGRAPH = 4,
  ROW = 8,
  CELL = 16,
  GROUP = 32,
  P_REQUIRES_END = 64,
  IN_TABLE = 128,
  ANCHOR = 256,
  BUTTON = 512,
  SELECT = 1024,
  TABLE_BREAKOUT = 2048,
  TABLE_BODY = 4096,
  IN_RUBY = 8192,
  IMPLIED_END = 1u << 14,
  IMPLIED_OPTGROUP = 2u << 14,
  IMPLIED_RTC = 3u << 14,
  IMPLIED_MASK = 3u << 14
};

static unsigned child_scope(unsigned parent, enum Tag tag, bool custom) {
  unsigned scope = parent & ~IMPLIED_MASK;
  if (tags[tag].special && tag != TAG_address && tag != TAG_div && tag != TAG_p)
    scope &= ~(LIST_ITEM | DEFINITION);
  switch (tag) {
    case TAG_table:
      scope = IN_TABLE | TABLE_BODY;
      break;
    case TAG_template:
    case TAG_html:
      scope = 0;
      break;
    case TAG_applet:
    case TAG_marquee:
    case TAG_object:
      scope &= ~(PARAGRAPH | BUTTON | SELECT | IN_RUBY | ANCHOR);
      break;
    case TAG_caption:
      scope &=
        ~(PARAGRAPH | BUTTON | SELECT | IN_RUBY | ANCHOR | TABLE_BODY | CELL);
      scope |= TABLE_BREAKOUT;
      break;
    case TAG_a:
      scope |= ANCHOR;
      break;
    case TAG_select:
      scope &= ~(PARAGRAPH | BUTTON | IN_RUBY);
      scope |= SELECT;
      break;
    case TAG_button:
      scope |= BUTTON;
      scope &= ~PARAGRAPH;
      break;
    case TAG_td:
    case TAG_th:
      scope &=
        ~(LIST_ITEM |
          DEFINITION |
          PARAGRAPH |
          ANCHOR |
          BUTTON |
          SELECT |
          IN_RUBY |
          TABLE_BODY);
      scope |= CELL;
      break;
    case TAG_li:
      scope |= LIST_ITEM;
      break;
    case TAG_dt:
    case TAG_dd:
      scope |= DEFINITION;
      break;
    case TAG_p:
      scope |= PARAGRAPH;
      break;
    case TAG_ruby:
      scope |= IN_RUBY;
      break;
    case TAG_tr:
      scope |= ROW;
      break;
    case TAG_tbody:
    case TAG_thead:
    case TAG_tfoot:
      scope |= GROUP;
      break;
    default:
      break;
  }
  switch (tag) {
    case TAG_p:
      break;
    case TAG_a:
    case TAG_audio:
    case TAG_del:
    case TAG_ins:
    case TAG_map:
    case TAG_noscript:
    case TAG_video:
      scope |= P_REQUIRES_END;
      break;
    default:
      if (custom) scope |= P_REQUIRES_END;
      else scope &= ~P_REQUIRES_END;
  }
  if (scope & (SELECT | IN_RUBY)) {
    switch (tag) {
      case TAG_dd:
      case TAG_dt:
      case TAG_li:
      case TAG_option:
      case TAG_p:
      case TAG_rb:
      case TAG_rp:
      case TAG_rt:
        scope |= IMPLIED_END;
        break;
      case TAG_optgroup:
        scope |= IMPLIED_OPTGROUP;
        break;
      case TAG_rtc:
        scope |= IMPLIED_RTC;
        break;
      default:
        break;
    }
  }
  return scope;
}
static bool closes_scoped(const Scanner *s, enum Tag next) {
  unsigned scope = s->scope;
  unsigned implied = scope & IMPLIED_MASK;
  if (
    implied &&
    (scope & SELECT) &&
    (next == TAG_hr ||
      next == TAG_optgroup ||
      (next == TAG_option && implied != IMPLIED_OPTGROUP))
  )
    return true;
  if (
    implied &&
    (scope & IN_RUBY) &&
    (next == TAG_rb ||
      next == TAG_rtc ||
      ((next == TAG_rp || next == TAG_rt) && implied != IMPLIED_RTC))
  )
    return true;
  if (next == TAG_table && (scope & TABLE_BODY)) return true;
  if (scope & TABLE_BREAKOUT) {
    switch (next) {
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
        break;
    }
  }
  if (
    (next == TAG_a && (scope & ANCHOR)) ||
    (next == TAG_nobr && in_end_scope(s, TAG_nobr, s->open[TAG_nobr])) ||
    (next == TAG_button && (scope & BUTTON)) ||
    ((next == TAG_select || next == TAG_input) && (scope & SELECT))
  )
    return true;
  if (next == TAG_li && (scope & LIST_ITEM)) return true;
  if ((next == TAG_dd || next == TAG_dt) && (scope & DEFINITION)) return true;
  if (
    (scope & PARAGRAPH) &&
    (closes_p(next) ||
      next == TAG_li ||
      next == TAG_dd ||
      next == TAG_dt ||
      next == TAG_center ||
      next == TAG_dir ||
      next == TAG_listing ||
      next == TAG_plaintext ||
      next == TAG_summary ||
      next == TAG_xmp)
  )
    return true;
  if ((next == TAG_td || next == TAG_th) && (scope & CELL)) return true;
  if (next == TAG_tr && (scope & (ROW | CELL))) return true;
  return (next == TAG_thead ||
           next == TAG_tfoot ||
           next == TAG_tbody ||
           next == TAG_caption ||
           next == TAG_col ||
           next == TAG_colgroup) &&
    (scope & (GROUP | ROW | CELL));
}
static bool metadata(enum Tag tag) {
  switch (tag) {
    case TAG_base:
    case TAG_basefont:
    case TAG_bgsound:
    case TAG_link:
    case TAG_meta:
    case TAG_noscript:
    case TAG_script:
    case TAG_style:
    case TAG_template:
    case TAG_title:
    case TAG_noframes:
      return true;
    default:
      return false;
  }
}

static enum TemplateMode template_mode_for_start(enum Tag tag) {
  if (metadata(tag) && tag != TAG_noscript) return TEMPLATE_INITIAL;
  switch (tag) {
    case TAG_caption:
    case TAG_colgroup:
    case TAG_tbody:
    case TAG_tfoot:
    case TAG_thead:
      return TEMPLATE_TABLE;
    case TAG_col:
      return TEMPLATE_COLUMNS;
    case TAG_tr:
      return TEMPLATE_GROUP;
    case TAG_td:
    case TAG_th:
      return TEMPLATE_ROW;
    default:
      return TEMPLATE_BODY;
  }
}

static bool template_table_rules(const Scanner *s) {
  return s->template_mode == TEMPLATE_TABLE ||
    s->template_mode == TEMPLATE_GROUP ||
    s->template_mode == TEMPLATE_ROW;
}

static bool prevents_frameset(enum Tag tag, TSLexer *lexer) {
  switch (tag) {
    case TAG_applet:
    case TAG_area:
    case TAG_br:
    case TAG_button:
    case TAG_dd:
    case TAG_dt:
    case TAG_embed:
    case TAG_hr:
    case TAG_iframe:
    case TAG_image:
    case TAG_img:
    case TAG_keygen:
    case TAG_li:
    case TAG_listing:
    case TAG_marquee:
    case TAG_object:
    case TAG_pre:
    case TAG_select:
    case TAG_table:
    case TAG_template:
    case TAG_textarea:
    case TAG_wbr:
    case TAG_xmp:
      return true;
    case TAG_input:
      return !tag_matches(lexer, HIDDEN_INPUT);
    default:
      return false;
  }
}

static unsigned end_barriers(enum Tag tag, enum ElementSpace space) {
  const unsigned normal =
    (1u << END_NORMAL) | (1u << END_LIST) | (1u << END_BUTTON);
  if (space == FOREIGN_SCOPE_BOUNDARY) return normal | (1u << END_SPECIAL);
  if (space == FOREIGN_SPACE) return 0;
  unsigned mask = 1u << END_FOREIGN;
  if (tags[tag].special) mask |= 1u << END_SPECIAL;
  switch (tag) {
    case TAG_html:
    case TAG_table:
    case TAG_template:
      return mask | normal | (1u << END_TABLE);
    case TAG_applet:
    case TAG_caption:
    case TAG_marquee:
    case TAG_object:
    case TAG_select:
    case TAG_td:
    case TAG_th:
      return mask | normal;
    case TAG_ol:
    case TAG_ul:
      return mask | (1u << END_LIST);
    case TAG_button:
      return mask | (1u << END_BUTTON);
    default:
      return mask;
  }
}

static void change_end_depth(
  Scanner *s,
  enum Tag tag,
  enum ElementSpace space,
  int change
) {
  unsigned mask = end_barriers(tag, space);
  for (unsigned i = 0; mask; i++, mask >>= 1)
    if (mask & 1) s->end_depth[i] += change;
}

static bool begin_element(
  Scanner *s,
  TSLexer *lexer,
  const TagName *name,
  unsigned context
) {
  unsigned token = context;
  if (
    context == BEGIN_HEAD ||
    context == BEGIN_TEMPLATE ||
    context == AFTER_HEAD_ELEMENT ||
    context == AFTER_FRAMESET_NOFRAMES ||
    context == TABLE_ELEMENT
  )
    context = BEGIN_HTML;
  if (context == BEGIN_MATH_TEXT)
    context = spelled(name, "mglyph") || spelled(name, "malignmark")
      ? BEGIN_MATH
      : BEGIN_HTML;
  if (context == BEGIN_ANNOTATION)
    context = name->tag == TAG_svg ? BEGIN_SVG : BEGIN_MATH;
  if (!s->frameset_disallowed && context == BEGIN_HTML)
    s->frameset_disallowed = prevents_frameset(name->tag, lexer);
  Label *label = &s->label;
  *label = (Label){
    .stage = PUSHING,
    .kind = (uint16_t)(token == BEGIN_HEAD && name->tag == TAG_noscript
        ? KIND_HEAD_NOSCRIPT
        : element_kind(name, context, lexer))
  };
  bool template_table_child = token == BEGIN_TEMPLATE &&
    template_table_rules(s) &&
    template_mode_for_start(name->tag) == TEMPLATE_BODY;
  if (context == BEGIN_HTML && name->tag == TAG_form) {
    if (!s->open[TAG_template]) s->form_pointer = true;
    if (token == TABLE_ELEMENT || template_table_child)
      label->kind = KIND_TABLE_FORM;
  }
  bool html =
    context == BEGIN_HTML && name->tag != TAG_svg && name->tag != TAG_math;
  if (
    html &&
    name->tag == TAG_image &&
    !s->frameset_root &&
    tag_matches(lexer, COMPLETE_TAG)
  )
    label->kind = KIND_IMAGE;
  unsigned scope = html ? child_scope(s->scope, name->tag, custom_name(name))
                        : P_REQUIRES_END | (s->scope & IN_TABLE);
  if (token == TABLE_ELEMENT || template_table_child) scope |= TABLE_BREAKOUT;
  label->save = (uint16_t)(scope ^ s->scope);
  s->scope = (uint16_t)scope;
  enum ElementSpace space = html ? HTML_SPACE
    : label->kind == KIND_HTML_INTEGRATION ||
      label->kind == KIND_MATH_TEXT ||
      label->kind == KIND_ANNOTATION
    ? FOREIGN_SCOPE_BOUNDARY
    : FOREIGN_SPACE;
  enum Tag tag = name->tag;
  uint64_t previous;
  if (tag == TAG_other) previous = s->owners.owner;
  else if (!html) previous = s->foreign[tag];
  else {
    // Measure from the parent scope so a repeated nesting pattern uses
    // the same frame size at every depth.
    uint64_t outer = s->open[tag];
    previous = outer ? 1 + (end_scope(s, tag, false) - outer) / 2 : 0;
    if (tag == TAG_template) {
      previous = previous * TEMPLATE_MODE_COUNT + s->template_mode;
      s->template_mode = TEMPLATE_INITIAL;
    }
  }
  label->frame = tag |
    ((unsigned)space << TAG_BITS) |
    (enter_region(s, html, previous) << FRAME_BITS);
  change_end_depth(s, tag, space, 1);
  uint64_t stamp = end_scope(s, name->tag, !html);
  if (name->tag == TAG_other) {
    s->arbitrary_depth++;
    if (s->planning) {
      if (!track_open(s->planning, name, stamp)) {
        s->planning->failed = true;
        return false;
      }
    } else {
      label->prepare_owner = true;
    }
  } else if (!html || tags[tag].kind != VOID)
    set_open(s, tag, html, html ? stamp : s->region);
  return emit(lexer, token);
}

static bool begin_end(
  Scanner *s,
  TSLexer *lexer,
  unsigned boundary,
  unsigned fallback,
  const TagName *name
) {
  Label *label = &s->label;
  *label = (Label){
    .stage = POPPING,
    .fallback = (uint16_t)fallback,
    .end_id = TAG_COUNT
  };
  if (name) {
    label->end_id = (uint8_t)name->tag;
    if (name->tag == TAG_other) {
      if (s->planning && s->planning->depth) {
        const OpenName *top = &s->planning->open[s->planning->depth - 1];
        label->matches_other =
          same_open(top, name) && in_end_scope(s, TAG_other, top->scope);
      } else
        label->matches_other =
          s->owners.owner == 2 * (s->owners.closing + 1) + 1;
    }
  }
  return emit(lexer, boundary);
}

static bool match_name(Scanner *s, TSLexer *lexer, const bool *valid) {
  Label *label = &s->label;
  if (label->stage == PUSHING) {
    if (label->prepare_owner) {
      if (!next_owner(s, lexer)) return false;
      label->prepare_owner = false;
    }
    if (label->save) {
      unsigned bit = 0;
      while (!(label->save & (1u << bit))) bit++;
      unsigned digit = label->scope_digit ? bit / 4 : bit % 4;
      if (!valid[SAVE_0 + digit]) return false;
      if (label->scope_digit) label->save ^= (uint16_t)(1u << bit);
      label->scope_digit = (uint8_t)!label->scope_digit;
      return emit(lexer, SAVE_0 + digit);
    }
    if (label->frame) {
      unsigned token = PUSH_0 + (label->frame & 3);
      if (!valid[token]) return false;
      label->frame /= 4;
      return emit(lexer, token);
    }
    unsigned symbol = label->kind;
    if (!valid[symbol]) return false;
    *label = (Label){0};
    return emit(lexer, symbol);
  }
  for (unsigned digit = 0; digit < 4; digit++) {
    if (!valid[POP_0 + digit]) continue;
    label->frame = label->frame * 4 + digit;
    return emit(lexer, POP_0 + digit);
  }
  for (unsigned digit = 0; digit < 4; digit++) {
    if (!valid[RESTORE_0 + digit]) continue;
    if (label->scope_digit) {
      unsigned bit = 4u * (label->scope_digit - 1u) + digit;
      s->scope ^= (uint16_t)(1u << bit);
      label->scope_digit = 0;
    } else label->scope_digit = (uint8_t)(digit + 1u);
    return emit(lexer, RESTORE_0 + digit);
  }
  unsigned opened = label->frame & ((1u << TAG_BITS) - 1);
  enum ElementSpace space = (enum ElementSpace)((label->frame >> TAG_BITS) & 3);
  if (opened >= TAG_COUNT || space > FOREIGN_SCOPE_BOUNDARY) return false;
  unsigned finish = label->end_id == opened &&
      (opened != TAG_other || label->matches_other) &&
      (s->html_end != opened + 1u || space == HTML_SPACE)
    ? MATCHED_END
    : label->fallback;
  // The parent scope is available only after the grammar restores its bits.
  if (
    label->following_start &&
    closes_scoped(s, (enum Tag)(label->following_start - 1))
  )
    finish = FINISHED;
  if (!valid[finish]) return false;
  if (finish == MATCHED_END) {
    s->html_end = 0;
    if (opened == TAG_form && space == HTML_SPACE && !s->open[TAG_template])
      s->form_pointer = false;
  }
  uint64_t previous = leave_region(s, label->frame >> FRAME_BITS);
  change_end_depth(s, (enum Tag)opened, space, -1);
  if (opened == TAG_other) {
    if (s->planning) {
      OwnerScan *plan = s->planning;
      if (!plan->depth) return false;
      OpenName open = plan->open[--plan->depth];
      plan->heads[open.hash & (plan->open_capacity - 1)] = open.previous;
      plan->ends[open.index] = label->end_id == TAG_other
        ? 2 * (s->owners.closing + 1) + (finish == MATCHED_END)
        : 0;
      ts_free(open.name);
    } else s->owners.owner = (uint32_t)previous;
    if (finish == MATCHED_END) s->owners.closing++;
    if (!--s->arbitrary_depth) s->owners = (Owners){0};
  } else {
    bool html = space == HTML_SPACE;
    enum Tag tag = (enum Tag)opened;
    if (html && tag == TAG_template) {
      s->template_mode = (uint8_t)(previous % TEMPLATE_MODE_COUNT);
      previous /= TEMPLATE_MODE_COUNT;
    }
    if (html && previous)
      previous = end_scope(s, tag, false) - 2 * (previous - 1);
    set_open(s, tag, html, previous);
  }
  *label = (Label){0};
  return emit(lexer, finish);
}

static unsigned source_problem(TSLexer *lexer) {
  int32_t c = lexer->lookahead;
  if (lexer->eof(lexer)) return 0;
  if (!c) return NULL_SOURCE;
  if (c < 0 || (c >= 0xd800 && c <= 0xdfff)) return DECODE_ERROR;
  if ((c >= 0xfdd0 && c <= 0xfdef) || (c & 0xffff) >= 0xfffe)
    return NONCHARACTER_SOURCE;
  if ((c < 32 && !space(c)) || (c >= 127 && c <= 159)) return CONTROL_SOURCE;
  return 0;
}
static bool bad_input(TSLexer *lexer) {
  return source_problem(lexer) != 0;
}
static bool input_issue(TSLexer *lexer) {
  unsigned token = source_problem(lexer);
  do {
    advance(lexer);
  } while (source_problem(lexer) == token);
  lexer->mark_end(lexer);
  return emit(lexer, token);
}

static bool bad_attr(int32_t c) {
  return is_quote(c) || c == '<';
}
static bool bad_bare(int32_t c) {
  return bad_attr(c) || c == '=' || c == 96;
}
static bool text_character(TSLexer *lexer, unsigned token) {
  int32_t c = lexer->lookahead;
  if (lexer->eof(lexer) || bad_input(lexer) || c == '&') return false;
  switch (token) {
    case DATA_TEXT:
      return c != '<';
    case DOUBLE_TEXT:
      return c != '"';
    case SINGLE_TEXT:
      return c != '\'';
    default:
      return !bad_bare(c) && c != '>' && !space(c);
  }
}

static bool scan_name(Scanner *s, TSLexer *lexer, bool tag, bool duplicate) {
  uint32_t n = 0;
  bool invalid = false;
  do {
    invalid |= bad_input(lexer) ||
      (!tag && (bad_attr(lexer->lookahead) || lexer->lookahead == '='));
    advance(lexer);
    n++;
  } while (
    !lexer->eof(lexer) &&
    !tag_end(lexer->lookahead) &&
    (tag || lexer->lookahead != '=')
  );
  if (duplicate && lexer->eof(lexer)) return emit(lexer, DUPLICATE_NAME_EOF);
  if (invalid) {
    s->name_active = tag ? 2 : 1;
    s->name_remaining = n;
    return emit(lexer, tag ? TAG_PARTS : ATTR_PARTS);
  }
  lexer->mark_end(lexer);
  return emit(lexer, tag ? TAG_FULL_NAME : ATTR_FULL_NAME);
}

static unsigned name_part(TSLexer *lexer, unsigned mode) {
  unsigned token = source_problem(lexer);
  if (token) return token;
  if (mode == 3) return FRAGMENT_TEXT;
  if (mode == 2) return TAG_NAME_TEXT;
  if (lexer->lookahead == '=') return ATTR_EQUALS;
  return bad_attr(lexer->lookahead) ? ATTR_INVALID : ATTR_NAME_TEXT;
}
static bool name_parts(Scanner *s, TSLexer *lexer, const bool *valid) {
  unsigned mode = s->name_active;
  if (mode == 4) {
    if (!valid[FRAGMENT_BEGIN]) return false;
    s->name_active = 3;
    return emit(lexer, FRAGMENT_BEGIN);
  }
  if (!s->name_remaining) {
    unsigned end = mode == 3 ? FRAGMENT_END
      : mode == 2            ? TAG_NAME_END
                             : ATTR_NAME_END;
    if (!valid[end]) return false;
    s->name_active = 0;
    return emit(lexer, end);
  }
  if (lexer->eof(lexer)) return false;
  unsigned token = name_part(lexer, mode);
  if (!valid[token]) return false;
  do {
    advance(lexer);
    s->name_remaining--;
  } while (
    s->name_remaining && !lexer->eof(lexer) && name_part(lexer, mode) == token
  );
  lexer->mark_end(lexer);
  return emit(lexer, token);
}

static unsigned
take_prefix(TSLexer *lexer, const char *expected, bool insensitive) {
  unsigned n = 0;
  while (
    expected[n] &&
    (insensitive ? fold(lexer->lookahead) : lexer->lookahead) == expected[n]
  ) {
    advance(lexer);
    n++;
  }
  return n;
}
static bool take(TSLexer *lexer, const char *expected, bool insensitive) {
  return take_prefix(lexer, expected, insensitive) == strlen(expected);
}

static bool faulty_lexeme(
  Scanner *s,
  TSLexer *lexer,
  unsigned token,
  uint32_t length,
  bool name
) {
  bool parts = false;
  while (
    !lexer->eof(lexer) &&
    lexer->lookahead != '>' &&
    (!name || !space(lexer->lookahead))
  ) {
    parts |= bad_input(lexer);
    advance(lexer);
    length++;
  }
  if (parts) {
    s->name_active = 4;
    s->name_remaining = length;
  } else lexer->mark_end(lexer);
  return emit(lexer, token);
}

static bool doctype_word_end(TSLexer *lexer) {
  return lexer->eof(lexer) ||
    space(lexer->lookahead) ||
    lexer->lookahead == '>';
}

static bool scan_doctype_word(Scanner *s, TSLexer *lexer, bool name) {
  unsigned token = name             ? DOCTYPE_NAME
    : fold(lexer->lookahead) == 'p' ? PUBLIC_KEYWORD
                                    : SYSTEM_KEYWORD;
  const char *expected = name ? "html"
    : token == PUBLIC_KEYWORD ? "public"
                              : "system";
  unsigned length = take_prefix(lexer, expected, true);
  if (!expected[length] && (!name || doctype_word_end(lexer))) {
    lexer->mark_end(lexer);
    return emit(lexer, token);
  }
  if (length && lexer->eof(lexer)) {
    lexer->mark_end(lexer);
    return emit(lexer, name ? DOCTYPE_NAME_PREFIX : DOCTYPE_KEYWORD_PREFIX);
  }
  return faulty_lexeme(
    s,
    lexer,
    name ? INVALID_DOCTYPE : DOCTYPE_JUNK,
    length,
    name
  );
}

static bool markup_open(Scanner *s, TSLexer *lexer, const bool *valid) {
  if (lexer->lookahead == '!') {
    advance(lexer);
    lexer->mark_end(lexer);
    bool completable = true;
    if (lexer->lookahead == '-') {
      if (take(lexer, "--", false)) return false;
    } else if (fold(lexer->lookahead) == 'd') {
      if (take(lexer, "doctype", true)) return false;
    } else if (lexer->lookahead == '[') {
      completable = valid[CDATA_OPEN];
      if (take(lexer, "[CDATA[", false)) {
        if (valid[CDATA_OPEN]) {
          lexer->mark_end(lexer);
          return emit(lexer, CDATA_OPEN);
        }
        return valid[BOGUS_CDATA] && emit(lexer, BOGUS_CDATA);
      }
    }
    if (completable && lexer->eof(lexer) && valid[DECLARATION_PREFIX])
      return emit(lexer, DECLARATION_PREFIX);
    return valid[BOGUS_DECLARATION] && emit(lexer, BOGUS_DECLARATION);
  }
  if (!valid[BOGUS_PI]) return false;
  advance(lexer);
  lexer->mark_end(lexer);
  if (lexer->eof(lexer)) return false;
  char prefix[16] = {0};
  uint32_t length = 0;
  bool invalid = !alpha(lexer->lookahead) && lexer->lookahead != '_';
  while (
    !lexer->eof(lexer) &&
    !space(lexer->lookahead) &&
    lexer->lookahead != '?' &&
    lexer->lookahead != '>'
  ) {
    int32_t c = lexer->lookahead;
    invalid |= !alnum_ascii(c) && c != '-' && c != '_';
    if (length < sizeof(prefix) - 1)
      prefix[length] = (char)(c > 0 && c < 128 ? fold(c) : 1);
    length++;
    advance(lexer);
  }
  bool reserved = !lexer->eof(lexer) &&
    (strcmp(prefix, "xml") == 0 || strcmp(prefix, "xml-stylesheet") == 0);
  if (!invalid && !reserved) return false;
  s->span_length = length;
  s->span_token = !length ? PI_NAME_ABSENT : reserved ? RESERVED_PI : BAD_PI;
  return emit(lexer, BOGUS_PI);
}

static bool scan_cdata(Scanner *s, TSLexer *lexer) {
  uint32_t n = 0;
  unsigned brackets = 0;
  while (!lexer->eof(lexer)) {
    if (bad_input(lexer))
      return segment(s, lexer, CDATA_BEGIN, CDATA_TEXT, n, 0, 0);
    int32_t c = lexer->lookahead;
    advance(lexer);
    n++;
    if (c == '>' && brackets >= 2)
      return segment(s, lexer, CDATA_BEGIN, CDATA_TEXT, n - 3, CDATA_END, 3);
    brackets = c == ']' ? brackets + 1 : 0;
  }
  return segment(s, lexer, CDATA_BEGIN, CDATA_TEXT, n, CDATA_EOF, 0);
}

static bool ends_script_escape(TSLexer *lexer) {
  if (lexer->lookahead != '-') return false;
  do {
    advance(lexer);
  } while (lexer->lookahead == '-');
  if (lexer->lookahead != '>') return false;
  advance(lexer);
  return true;
}

static bool raw_body(
  Scanner *s,
  TSLexer *lexer,
  const bool *valid,
  enum Tag tag,
  unsigned symbol
) {
  bool consumed = false;
  enum { DATA, ESCAPED, DOUBLE_ESCAPED };
  while (!lexer->eof(lexer)) {
    lexer->mark_end(lexer);
    if (bad_input(lexer)) return consumed && emit(lexer, symbol);
    if (tags[tag].kind == RCDATA && lexer->lookahead == '&') {
      if (consumed) return emit(lexer, symbol);
      return false;
    }
    if (tag == TAG_script && s->script != DATA && lexer->lookahead == '-') {
      advance(lexer);
      if (ends_script_escape(lexer)) s->script = DATA;
    } else if (lexer->lookahead == '<' && tags[tag].kind != PLAIN) {
      advance(lexer);
      if (lexer->lookahead == '/') {
        advance(lexer);
        if (appropriate_name(lexer, tag)) {
          if (s->script == DOUBLE_ESCAPED) s->script = ESCAPED;
          else {
            if (consumed) return emit(lexer, symbol);
            s->script = DATA;
            return valid[BOUNDARY] &&
              begin_end(
                s,
                lexer,
                BOUNDARY,
                MISSING_END,
                &(TagName){.tag = tag}
              );
          }
        }
      } else if (
        tag == TAG_script && s->script == DATA && lexer->lookahead == '!'
      ) {
        advance(lexer);
        if (lexer->lookahead == '-') {
          advance(lexer);
          if (lexer->lookahead == '-')
            s->script = ends_script_escape(lexer) ? DATA : ESCAPED;
        }
      } else if (
        s->script == ESCAPED &&
        alpha(lexer->lookahead) &&
        appropriate_name(lexer, TAG_script)
      ) {
        s->script = DOUBLE_ESCAPED;
      }
    } else advance(lexer);
    consumed = true;
  }
  lexer->mark_end(lexer);
  if (consumed) return emit(lexer, symbol);
  s->script = DATA;
  return valid[BOUNDARY] &&
    begin_end(s, lexer, BOUNDARY, UNFINISHED_ELEMENT, NULL);
}

static bool
implied_element(Scanner *s, TSLexer *lexer, enum Tag tag, unsigned token) {
  begin_element(s, lexer, &(TagName){.tag = tag}, BEGIN_HTML);
  if (tag == TAG_body) s->frameset_disallowed = false;
  s->label.kind = (uint16_t)(IMPLIED_KIND_HTML + token - IMPLY_HTML);
  return emit(lexer, token);
}

static bool head_end(enum Tag tag) {
  return tag == TAG_head || tag == TAG_html || tag == TAG_body || tag == TAG_br;
}

static bool document_section(
  Scanner *s,
  TSLexer *lexer,
  const bool *valid,
  enum Tag tag,
  bool closing,
  bool eof
) {
  if (valid[DOCTYPE_ABSENT] || valid[DOCTYPE_EOF]) {
    unsigned token = eof ? DOCTYPE_EOF : DOCTYPE_ABSENT;
    return valid[token] && emit(lexer, token);
  }
  if (
    closing &&
    valid[STRAY_END] &&
    (!head_end(tag) || (tag == TAG_head && valid[IMPLY_BODY]))
  )
    return emit(lexer, STRAY_END);
  if (
    !closing &&
    valid[IGNORED_START] &&
    ((tag == TAG_html && !valid[IMPLY_HTML]) ||
      (tag == TAG_head && valid[IMPLY_BODY]))
  )
    return emit(lexer, IGNORED_START);
  if (
    valid[AFTER_HEAD_ELEMENT] &&
    !closing &&
    metadata(tag) &&
    tag != TAG_noscript
  ) {
    return begin_element(s, lexer, &(TagName){.tag = tag}, AFTER_HEAD_ELEMENT);
  }
  const enum Tag sections[] = {TAG_html, TAG_head, TAG_body};
  for (unsigned i = 0; i < 3; i++) {
    if (
      valid[EXPLICIT_BEGIN_HTML + i] &&
      !closing &&
      (tag == sections[i] || (i == 2 && tag == TAG_frameset))
    ) {
      if (i == 2 && tag == TAG_frameset) s->frameset_root = true;
      if (tag == TAG_body) s->frameset_disallowed = true;
      begin_element(s, lexer, &(TagName){.tag = tag}, BEGIN_HTML);
      return emit(lexer, EXPLICIT_BEGIN_HTML + i);
    }
    if (valid[IMPLY_HTML + i])
      return implied_element(s, lexer, sections[i], IMPLY_HTML + i);
  }
  return false;
}

static bool text_boundary(Scanner *s, TSLexer *lexer, const bool *valid) {
  if (valid[HEAD_NOSCRIPT_BOUNDARY])
    return begin_end(s, lexer, HEAD_NOSCRIPT_BOUNDARY, MISSING_END, NULL);
  unsigned token = valid[BOUNDARY_HEAD] ? BOUNDARY_HEAD : BOUNDARY_COLGROUP;
  return valid[token] && begin_end(s, lexer, token, FINISHED, NULL);
}

static bool table_child(enum Tag tag, const bool *valid) {
  if (tag == TAG_style || tag == TAG_script || tag == TAG_template) return true;
  if (valid[IMPLY_TBODY])
    return tag == TAG_caption ||
      tag == TAG_colgroup ||
      tag == TAG_thead ||
      tag == TAG_tbody ||
      tag == TAG_tfoot;
  return valid[IMPLY_TR] ? tag == TAG_tr : tag == TAG_td || tag == TAG_th;
}

static bool ignored_start(const Scanner *s, enum Tag tag, const bool *valid) {
  if (valid[BOUNDARY_HEAD]) return tag == TAG_html || tag == TAG_head;
  if (valid[HEAD_NOSCRIPT_BOUNDARY])
    return tag == TAG_html || tag == TAG_head || tag == TAG_noscript;
  if (valid[BOUNDARY_COLGROUP]) return tag == TAG_html;
  if (
    s->template_mode == TEMPLATE_COLUMNS &&
    tag != TAG_col &&
    tag != TAG_template
  )
    return true;
  switch (tag) {
    case TAG_html:
    case TAG_body:
    case TAG_head:
      return true;
    case TAG_frame:
      return !valid[FRAMESET_TEXT];
    case TAG_frameset:
      return !valid[FRAMESET_TEXT] && s->frameset_disallowed;
    case TAG_form:
      return s->form_pointer && !s->open[TAG_template];
    case TAG_table:
      return template_table_rules(s) &&
        !(s->scope & (IN_TABLE | CELL)) &&
        !in_end_scope(s, TAG_caption, s->open[TAG_caption]);
    case TAG_select:
      return s->ignore_select && !(s->scope & SELECT);
    case TAG_caption:
    case TAG_col:
    case TAG_colgroup:
    case TAG_tbody:
    case TAG_td:
    case TAG_tfoot:
    case TAG_th:
    case TAG_thead:
    case TAG_tr:
      if (
        (s->scope & (IN_TABLE | GROUP | ROW | CELL)) ||
        in_end_scope(s, TAG_caption, s->open[TAG_caption])
      )
        return false;
      switch (s->template_mode) {
        case TEMPLATE_TABLE:
          return false;
        case TEMPLATE_COLUMNS:
          return tag != TAG_col;
        case TEMPLATE_GROUP:
          return tag != TAG_tr && tag != TAG_th && tag != TAG_td;
        case TEMPLATE_ROW:
          return tag != TAG_th && tag != TAG_td;
        default:
          return true;
      }
    default:
      return false;
  }
}

static bool
stray_end(Scanner *s, enum Tag tag, bool can_close, const bool *valid) {
  if (valid[BOUNDARY_HEAD]) return !head_end(tag);
  if (valid[HEAD_NOSCRIPT_BOUNDARY])
    return tag != TAG_noscript && tag != TAG_br;
  if (valid[BOUNDARY_COLGROUP])
    return tag == TAG_col || (tag == TAG_template && !s->open[TAG_template]);
  if (valid[FRAMESET_TEXT]) return tag != TAG_frameset;
  if (tag != TAG_other && s->region && s->foreign[tag] == s->region)
    return !can_close;
  if (tag == TAG_form) {
    bool in_template = s->open[TAG_template] != 0;
    if (
      !in_end_scope(s, tag, s->open[tag]) || (!in_template && !s->form_pointer)
    ) {
      if (!in_template) s->form_pointer = false;
      return true;
    }
  }
  if (!can_close) return true;
  if (tag == TAG_other) return !s->arbitrary_depth;
  return !in_end_scope(s, tag, s->open[tag]);
}

static bool foreign_breakout(const TagName *name, TSLexer *lexer) {
  switch (name->tag) {
    case TAG_b:
    case TAG_big:
    case TAG_blockquote:
    case TAG_body:
    case TAG_br:
    case TAG_center:
    case TAG_code:
    case TAG_dd:
    case TAG_div:
    case TAG_dl:
    case TAG_dt:
    case TAG_em:
    case TAG_embed:
    case TAG_h1:
    case TAG_h2:
    case TAG_h3:
    case TAG_h4:
    case TAG_h5:
    case TAG_h6:
    case TAG_head:
    case TAG_hr:
    case TAG_i:
    case TAG_img:
    case TAG_li:
    case TAG_listing:
    case TAG_menu:
    case TAG_meta:
    case TAG_nobr:
    case TAG_ol:
    case TAG_p:
    case TAG_pre:
    case TAG_ruby:
    case TAG_s:
    case TAG_small:
    case TAG_span:
    case TAG_strong:
    case TAG_strike:
    case TAG_sub:
    case TAG_sup:
    case TAG_table:
    case TAG_tt:
    case TAG_u:
    case TAG_ul:
    case TAG_var:
      return true;
    case TAG_font:
      return tag_matches(lexer, FONT_BREAKOUT);
    default:
      return false;
  }
}

static bool element_boundary(
  Scanner *s,
  TSLexer *lexer,
  const bool *valid,
  const TagName *name,
  bool closing,
  bool eof
) {
  enum Tag tag = name->tag;
  bool opening = !closing && !eof;
  bool template_parent = valid[BEGIN_TEMPLATE];
  if (opening && template_parent && s->template_mode == TEMPLATE_INITIAL)
    s->template_mode = (uint8_t)template_mode_for_start(tag);
  unsigned boundary = BOUNDARY;
  unsigned fallback = eof ? UNFINISHED_ELEMENT : MISSING_END;
  bool can_close = valid[BOUNDARY] ||
    valid[FOREIGN_BOUNDARY] ||
    valid[HEAD_NOSCRIPT_BOUNDARY] ||
    valid[HEADING_BOUNDARY];
  bool implied = false, omit_at_parent_end = false;
  if (valid[HEADING_BOUNDARY]) {
    boundary = HEADING_BOUNDARY;
    implied = opening && tag >= TAG_h1 && tag <= TAG_h6;
  }
  if (valid[HEAD_NOSCRIPT_BOUNDARY]) {
    boundary = HEAD_NOSCRIPT_BOUNDARY;
    if (opening)
      implied = tag != TAG_link &&
        tag != TAG_meta &&
        tag != TAG_style &&
        tag != TAG_noframes &&
        tag != TAG_basefont &&
        tag != TAG_bgsound;
  }
  if (valid[FOREIGN_BOUNDARY]) {
    boundary = FOREIGN_BOUNDARY;
    implied = opening && foreign_breakout(name, lexer);
  }
  for (unsigned i = 0; i < TAG_COUNT; i++) {
    unsigned symbol = tags[i].boundary;
    if (symbol && valid[symbol]) {
      can_close = true;
      boundary = symbol;
      implied = omitted_before((enum Tag)i, tag, closing, eof);
      if (i == TAG_p && (closing || eof) && (s->scope & P_REQUIRES_END))
        implied = false;
      if (i == TAG_head && opening && !metadata(tag)) implied = true;
      if (implied) fallback = FINISHED;
      else if (opening)
        omit_at_parent_end =
          omitted_before((enum Tag)i, TAG_other, false, true) &&
          (i != TAG_p || !(s->scope & P_REQUIRES_END));
      break;
    }
  }
  if (opening) {
    if (
      tag == TAG_frameset &&
      can_close &&
      !s->frameset_disallowed &&
      s->open[TAG_body] &&
      (s->frameset_root || valid[BEGIN_HTML] || valid[BEGIN_MATH_TEXT])
    ) {
      s->frameset_root = true;
      return begin_end(
        s,
        lexer,
        boundary,
        omit_at_parent_end ? FINISHED : fallback,
        NULL
      );
    }
    if (
      valid[AFTER_FRAMESET_NOFRAMES] && s->frameset_root && tag == TAG_noframes
    )
      return begin_element(s, lexer, name, AFTER_FRAMESET_NOFRAMES);
    bool invalid_frame_child = valid[FRAMESET_TEXT] &&
      tag != TAG_frameset &&
      tag != TAG_frame &&
      tag != TAG_noframes;
    if (
      valid[IGNORED_START] &&
      (invalid_frame_child || ignored_start(s, tag, valid))
    ) {
      s->ignore_select = false;
      if (tag == TAG_body && !valid[FRAMESET_TEXT] && !s->open[TAG_template])
        s->frameset_disallowed = true;
      return emit(lexer, tags[tag].kind == VOID ? KIND_VOID : IGNORED_START);
    }
  } else if (closing && s->html_end != tag + 1u) {
    if (valid[FOREIGN_BOUNDARY] && (tag == TAG_p || tag == TAG_br))
      return begin_end(s, lexer, FOREIGN_BOUNDARY, MISSING_END, NULL);
    if (
      valid[STRAY_END] &&
      (stray_end(s, tag, can_close, valid) ||
        (tag == TAG_other && !closes_arbitrary(s, name)))
    ) {
      if (tag == TAG_other && s->arbitrary_depth) s->owners.closing++;
      if (
        tag == TAG_br &&
        valid[DATA_TEXT] &&
        !valid[CDATA_OPEN] &&
        !valid[FRAMESET_TEXT]
      )
        s->frameset_disallowed = true;
      return emit(lexer, STRAY_END);
    }
    // Once the HTML rules select an ancestor, unwinding through foreign
    // content must not redirect this token to a foreign namesake.
    if (
      can_close &&
      tag != TAG_other &&
      s->foreign[tag] &&
      s->foreign[tag] != s->region &&
      in_end_scope(s, tag, s->open[tag])
    )
      s->html_end = (uint8_t)(tag + 1);
  }
  if (can_close && (!opening || implied || closes_scoped(s, tag))) {
    if (opening && tag == TAG_select && (s->scope & SELECT))
      s->ignore_select = true;
    begin_end(s, lexer, boundary, fallback, closing ? name : NULL);
    if (omit_at_parent_end) s->label.following_start = (uint8_t)(tag + 1);
    return true;
  }
  if (!opening) return false;
  if (tag == TAG_td || tag == TAG_th || tag == TAG_tr) {
    if (
      valid[IMPLY_TBODY] &&
      (!template_parent || s->template_mode == TEMPLATE_TABLE)
    )
      return implied_element(s, lexer, TAG_tbody, IMPLY_TBODY);
    if (
      tag != TAG_tr &&
      valid[IMPLY_TR] &&
      (!template_parent || s->template_mode == TEMPLATE_GROUP)
    )
      return implied_element(s, lexer, TAG_tr, IMPLY_TR);
  }
  if (
    tag == TAG_col &&
    valid[IMPLY_COLGROUP] &&
    (!template_parent || s->template_mode == TEMPLATE_TABLE)
  )
    return implied_element(s, lexer, TAG_colgroup, IMPLY_COLGROUP);
  if (valid[TABLE_ELEMENT] && !table_child(tag, valid))
    return begin_element(s, lexer, name, TABLE_ELEMENT);
  for (unsigned context = BEGIN_HTML; context <= BEGIN_TEMPLATE; context++)
    if (valid[context]) return begin_element(s, lexer, name, context);
  return false;
}

static bool scan_structure(Scanner *s, TSLexer *lexer, const bool *valid) {
  if (s->label.stage != IDLE) return match_name(s, lexer, valid);
  bool section = valid[DOCTYPE_ABSENT] ||
    valid[DOCTYPE_EOF] ||
    valid[IMPLY_HTML] ||
    valid[IMPLY_HEAD] ||
    valid[IMPLY_BODY] ||
    (s->frameset_root && valid[EXPLICIT_BEGIN_BODY]);
  if (!section) {
    if (valid[EMPTY_BOUNDARY])
      return begin_end(s, lexer, EMPTY_BOUNDARY, FINISHED, NULL);
    for (unsigned i = 0; i < TAG_COUNT; i++) {
      unsigned body = tags[i].body;
      if (body && valid[body])
        return raw_body(s, lexer, valid, (enum Tag)i, body);
    }
  }
  bool eof = lexer->eof(lexer), closing = false;
  TagName name = {.tag = TAG_other};
  if (!eof) {
    if (lexer->lookahead != '<') {
      if (space(lexer->lookahead)) return false;
      return section
        ? document_section(s, lexer, valid, TAG_other, false, false)
        : text_boundary(s, lexer, valid);
    }
    advance(lexer);
    if (lexer->lookahead == '!' || lexer->lookahead == '?')
      return markup_open(s, lexer, valid);
    closing = lexer->lookahead == '/';
    if (closing) advance(lexer);
    if (!alpha(lexer->lookahead)) {
      unsigned token = lexer->eof(lexer) ? UNFINISHED_OPEN
        : !closing                       ? INVALID_OPEN
        : lexer->lookahead == '>'        ? EMPTY_END_NAME
                                         : BAD_END_OPEN;
      bool text = token == INVALID_OPEN || token == UNFINISHED_OPEN;
      if (token == UNFINISHED_OPEN && valid[DOCTYPE_EOF])
        return emit(lexer, DOCTYPE_EOF);
      if (text && section)
        return document_section(s, lexer, valid, TAG_other, false, false);
      if (!valid[token]) return !section && text_boundary(s, lexer, valid);
      if (token == EMPTY_END_NAME) advance(lexer);
      if (text && valid[DATA_TEXT]) s->frameset_disallowed = true;
      lexer->mark_end(lexer);
      return emit(lexer, token);
    }
    if (!read_label(lexer, &name)) {
      ts_free(name.overflow);
      return false;
    }
  }
  bool result = section
    ? document_section(s, lexer, valid, name.tag, closing, eof)
    : element_boundary(s, lexer, valid, &name, closing, eof);
  ts_free(name.overflow);
  return result;
}

void *tree_sitter_html_external_scanner_create(void) {
  return ts_calloc(1, sizeof(Scanner));
}
void tree_sitter_html_external_scanner_destroy(void *payload) {
  ts_free(payload);
}

static char *put_number(char *p, uint64_t value) {
  while (value >= 128) {
    *p++ = (char)((value & 127) | 128);
    value >>= 7;
  }
  *p++ = (char)value;
  return p;
}

static bool get_number(
  const char **input,
  const char *end,
  uint64_t limit,
  uint64_t *result
) {
  uint64_t value = 0;
  for (unsigned shift = 0; *input < end && shift < 64; shift += 7) {
    unsigned byte = (uint8_t)*(*input)++;
    if ((uint64_t)(byte & 127) > (limit >> shift)) return false;
    value |= (uint64_t)(byte & 127) << shift;
    if (!(byte & 128)) {
      if (value > limit) return false;
      *result = value;
      return true;
    }
  }
  return false;
}

static char *write_label(char *p, const Label *label) {
  *p++ = (char)(label->stage |
    (label->scope_digit << 2) |
    (label->matches_other ? 64 : 0) |
    (label->prepare_owner ? 128 : 0));
  *p++ = (char)label->end_id;
  *p++ = (char)label->following_start;
  p = put_number(p, label->frame);
  p = put_number(p, label->kind);
  p = put_number(p, label->fallback);
  return put_number(p, label->save);
}

static void read_saved_label(Label *label, const char *p, const char *end) {
  if (end - p < 3) return;
  unsigned flags = (uint8_t)*p++;
  Label value = {
    .stage = flags & 3,
    .scope_digit = (flags >> 2) & 7,
    .matches_other = (flags & 64) != 0,
    .prepare_owner = (flags & 128) != 0,
    .end_id = (uint8_t)p[0],
    .following_start = (uint8_t)p[1]
  };
  p += 2;
  uint64_t kind, fallback, save;
  if (
    value.scope_digit > 4 ||
    !get_number(&p, end, UINT64_MAX, &value.frame) ||
    !get_number(&p, end, UINT16_MAX, &kind) ||
    !get_number(&p, end, UINT16_MAX, &fallback) ||
    !get_number(&p, end, UINT16_MAX, &save) ||
    p != end
  )
    return;
  value.kind = (uint16_t)kind;
  value.fallback = (uint16_t)fallback;
  value.save = (uint16_t)save;
  *label = value;
}

static char *write_phase(const Scanner *s, char *buffer) {
  if (s->label.stage != IDLE) {
    buffer[0] = 1;
    return write_label(buffer + 1, &s->label);
  }
  if (s->name_active) {
    buffer[0] = (char)(2 + s->name_active);
    memcpy(buffer + 1, &s->name_remaining, 4);
    return buffer + 5;
  }
  if (s->span_token) {
    buffer[0] = 2;
    buffer[1] = (char)s->span_token;
    memcpy(buffer + 2, &s->span_length, 4);
    buffer[6] = (char)s->following_token;
    buffer[7] = (char)s->following_length;
    return buffer + 8;
  }
  if (!s->remaining) return buffer;
  *buffer++ = 0;
  memcpy(buffer, &s->remaining, 4);
  memcpy(buffer + 4, &s->base, 4);
  unsigned bytes = (s->remaining - s->base + 7) / 8;
  memcpy(buffer + 8, s->duplicate, bytes);
  return buffer + 8 + bytes;
}

// A large attribute window or many distinct open tags can shorten the saved
// cache. Keep only whole runs so the next child can resume from its parent.
static unsigned complete_runs(const char *cache, unsigned available) {
  const char *p = cache, *end = cache + available, *last = cache;
  while (p < end) {
    uint64_t record, extra;
    if (
      !get_number(&p, end, UINT64_MAX, &record) ||
      ((record & 1) && !get_number(&p, end, UINT32_MAX, &extra))
    )
      break;
    last = p;
  }
  return (unsigned)(last - cache);
}

unsigned
tree_sitter_html_external_scanner_serialize(void *payload, char *buffer) {
  const Scanner *s = payload;
  if (!s) return 0;
  char *start = buffer;
  memcpy(buffer, &s->scope, sizeof(s->scope));
  buffer += 2;
  const Owners *owners = &s->owners;
  bool has_owners = owners->owner ||
    owners->closing ||
    owners->repeat ||
    owners->offset < owners->size;
  unsigned flags = s->script |
    (s->ignore_select ? 4 : 0) |
    (s->frameset_root ? 8 : 0) |
    (has_owners ? 16 : 0) |
    (s->form_pointer ? 32 : 0) |
    (s->frameset_disallowed ? 64 : 0);
  *buffer++ = (char)flags;
  *buffer++ = (char)s->region;
  *buffer++ = (char)s->html_end;
  *buffer++ = (char)s->template_mode;
  memcpy(buffer, s->present, TAG_BYTES);
  buffer += TAG_BYTES;
  char *entries = buffer;
  for (unsigned group = 0; group < TAG_BYTES; group++) {
    for (
      unsigned bits = s->present[group], i = group * 8; bits; bits >>= 1, i++
    ) {
      if (!(bits & 1)) continue;
      buffer = put_number(buffer, s->open[i] | (uint64_t)(s->foreign[i] != 0));
      if (s->foreign[i]) *buffer++ = (char)s->foreign[i];
    }
  }
  if (
    buffer == entries &&
    !s->region &&
    !s->html_end &&
    !s->template_mode &&
    !s->arbitrary_depth &&
    !flags &&
    !s->scope &&
    !s->remaining &&
    !s->span_token &&
    !s->name_active &&
    s->label.stage == IDLE
  )
    return 0;
  buffer = put_number(buffer, s->arbitrary_depth);
  for (unsigned i = 0; i < END_ANY; i++)
    buffer = put_number(buffer, s->end_depth[i]);
  if (!has_owners) return (unsigned)(write_phase(s, buffer) - start);
  char *length = buffer++;
  buffer = write_phase(s, buffer);
  *length = (char)(buffer - length - 1);
  buffer = put_number(buffer, owners->closing);
  buffer = put_number(buffer, owners->owner);
  buffer = put_number(buffer, owners->previous);
  buffer = put_number(buffer, owners->step);
  buffer = put_number(buffer, owners->repeat);
  unsigned available =
    TREE_SITTER_SERIALIZATION_BUFFER_SIZE - (unsigned)(buffer - start);
  const char *cache = s->owner_cache + owners->offset;
  unsigned size = owners->size - owners->offset;
  if (size > available) size = complete_runs(cache, available);
  memcpy(buffer, cache, size);
  return (unsigned)(buffer - start) + size;
}
void tree_sitter_html_external_scanner_deserialize(
  void *payload,
  const char *buffer,
  unsigned size
) {
  Scanner *s = payload;
  if (!s) return;
  memset(s, 0, offsetof(Scanner, owner_cache));
  if (size < 6 + TAG_BYTES || size > TREE_SITTER_SERIALIZATION_BUFFER_SIZE)
    return;
  const char *end = buffer + size;
  memcpy(&s->scope, buffer, 2);
  buffer += 2;
  s->frameset_root = (*buffer & 8) != 0;
  bool has_owners = (*buffer & 16) != 0;
  s->form_pointer = (*buffer & 32) != 0;
  s->frameset_disallowed = (*buffer & 64) != 0;
  s->ignore_select = (*buffer & 4) != 0;
  s->script = (uint8_t)*buffer++ & 3;
  s->region = (uint8_t)*buffer++;
  s->html_end = (uint8_t)*buffer++;
  s->template_mode = (uint8_t)*buffer++;
  const uint8_t *present = (const uint8_t *)buffer;
  buffer += TAG_BYTES;
  for (unsigned group = 0; group < TAG_BYTES; group++) {
    for (
      unsigned bits = present[group], tag = group * 8; bits; bits >>= 1, tag++
    ) {
      if (!(bits & 1)) continue;
      uint64_t value;
      if (
        tag >= TAG_other ||
        !get_number(&buffer, end, (uint64_t)UINT32_MAX * 2 + 3, &value)
      )
        return;
      if (value & 1) {
        if (buffer == end) return;
        s->foreign[tag] = (uint8_t)*buffer++;
      }
      if (tags[tag].kind != VOID && tags[tag].kind != FOREIGN)
        s->open[tag] = value & ~UINT64_C(1);
      if (s->open[tag] || s->foreign[tag])
        s->present[group] |= (uint8_t)(1u << (tag % 8));
    }
  }
  uint64_t depth;
  if (!get_number(&buffer, end, UINT32_MAX, &depth)) return;
  s->arbitrary_depth = (uint32_t)depth;
  for (unsigned i = 0; i < END_ANY; i++) {
    if (!get_number(&buffer, end, UINT32_MAX, &depth)) return;
    s->end_depth[i] = (uint32_t)depth;
  }
  if (has_owners) {
    if (buffer == end) return;
    unsigned length = (uint8_t)*buffer++;
    if ((size_t)(end - buffer) < length) return;
    const char *phase_end = buffer + length, *p = phase_end;
    uint64_t closing, owner, previous, step, repeat;
    if (
      !get_number(&p, end, UINT32_MAX, &closing) ||
      !get_number(&p, end, UINT32_MAX, &owner) ||
      !get_number(&p, end, UINT32_MAX, &previous) ||
      !get_number(&p, end, UINT32_MAX, &step) ||
      !get_number(&p, end, UINT32_MAX, &repeat)
    )
      return;
    s->owners = (Owners){
      .closing = (uint32_t)closing,
      .owner = (uint32_t)owner,
      .previous = (uint32_t)previous,
      .step = (uint32_t)step,
      .repeat = (uint32_t)repeat,
      .size = (uint16_t)(end - p)
    };
    memcpy(s->owner_cache, p, (size_t)(end - p));
    end = phase_end;
  }
  size = (unsigned)(end - buffer);
  if (!size) return;
  if (*buffer >= 3 && *buffer <= 6) {
    if (size == 5) {
      s->name_active = (uint8_t)*buffer - 2;
      memcpy(&s->name_remaining, buffer + 1, 4);
    }
    return;
  }
  if (*buffer == 2) {
    if (size == 8) {
      s->span_token = (uint8_t)buffer[1];
      s->following_token = (uint8_t)buffer[6];
      s->following_length = (uint8_t)buffer[7];
      memcpy(&s->span_length, buffer + 2, 4);
    }
    return;
  }
  if (*buffer++ == 1) {
    read_saved_label(&s->label, buffer, end);
    return;
  }
  size--;
  if (size < 8 || size > 8 + WINDOW_BYTES) return;
  uint32_t remaining, base;
  memcpy(&remaining, buffer, 4);
  memcpy(&base, buffer + 4, 4);
  if (base > remaining || remaining - base > (size - 8) * 8) return;
  s->remaining = remaining;
  s->base = base;
  memcpy(s->duplicate, buffer + 8, size - 8);
}

bool tree_sitter_html_external_scanner_scan(
  void *payload,
  TSLexer *lexer,
  const bool *valid
) {
  Scanner *s = payload;
  if (!s || valid[ERROR_SENTINEL]) return false;
  lexer->mark_end(lexer);
  if (s->span_token && valid[s->span_token]) {
    unsigned token = s->span_token;
    bool parts = false;
    for (uint32_t i = 0; i < s->span_length && !lexer->eof(lexer); i++) {
      parts |= token == BAD_PI && bad_input(lexer);
      if (token == CDATA_TEXT && !space(lexer->lookahead))
        s->frameset_disallowed = true;
      advance(lexer);
    }
    if (parts) {
      s->name_active = 4;
      s->name_remaining = s->span_length;
    } else lexer->mark_end(lexer);
    s->span_token = s->following_token;
    s->span_length = s->following_length;
    s->following_token = 0;
    s->following_length = 0;
    return emit(lexer, token);
  }
  if (s->name_active) return name_parts(s, lexer, valid);
  if (valid[ATTRIBUTES_BEGIN]) {
    if (!plan(s, lexer, true)) return false;
    return emit(lexer, ATTRIBUTES_BEGIN);
  }
  if (s->remaining && (valid[PLAN_DUPLICATE] || valid[PLAN_PLAIN])) {
    if (s->remaining <= s->base && !plan(s, lexer, false)) return false;
    uint32_t index = s->remaining - 1 - s->base;
    unsigned token = s->duplicate[index / 8] & (1u << (index % 8))
      ? PLAN_DUPLICATE
      : PLAN_PLAIN;
    if (!valid[token]) return false;
    s->remaining--;
    return emit(lexer, token);
  }
  if (valid[TAG_FULL_NAME] && alpha(lexer->lookahead))
    return scan_name(s, lexer, true, false);
  if (valid[ATTR_FULL_NAME] && !lexer->eof(lexer) && !tag_end(lexer->lookahead))
    return scan_name(s, lexer, false, valid[DUPLICATE_NAME_EOF]);
  if (valid[BOGUS_EOF] && lexer->eof(lexer)) return emit(lexer, BOGUS_EOF);
  if (
    valid[ATTR_GAP] &&
    !valid[BARE_TEXT] &&
    !(valid[HAS_ASSIGNMENT] && lexer->lookahead == '=') &&
    !lexer->eof(lexer) &&
    !tag_end(lexer->lookahead)
  )
    return emit(lexer, ATTR_GAP);
  if (
    valid[BARE_BEGIN] &&
    !lexer->eof(lexer) &&
    !space(lexer->lookahead) &&
    lexer->lookahead != '>' &&
    !is_quote(lexer->lookahead)
  )
    return emit(lexer, BARE_BEGIN);
  if (valid[DOCTYPE_NO_GAP] && !space(lexer->lookahead))
    return emit(
      lexer,
      (lexer->lookahead == '>' || lexer->eof(lexer)) ? DOCTYPE_NO_GAP
                                                     : DOCTYPE_GAP
    );
  if (
    valid[DOCTYPE_NAME_ABSENT] && (lexer->lookahead == '>' || lexer->eof(lexer))
  )
    return emit(
      lexer,
      lexer->eof(lexer) ? DOCTYPE_NAME_EOF : DOCTYPE_NAME_ABSENT
    );
  if ((valid[DOCTYPE_NAME] || valid[DOCTYPE_JUNK]) && !doctype_word_end(lexer))
    return scan_doctype_word(s, lexer, valid[DOCTYPE_NAME]);
  if (
    (valid[DOCTYPE_EXTENSION] || valid[SECOND_ID]) && space(lexer->lookahead)
  ) {
    spaces(lexer);
    if (lexer->lookahead == '>' || lexer->eof(lexer)) return false;
    return valid[DOCTYPE_EXTENSION]
      ? emit(lexer, DOCTYPE_EXTENSION)
      : is_quote(lexer->lookahead) && emit(lexer, SECOND_ID);
  }
  if (valid[SECOND_ID] && is_quote(lexer->lookahead))
    return emit(lexer, SECOND_ID);
  if (valid[PI_TARGET_EOF] && lexer->eof(lexer))
    return emit(lexer, PI_TARGET_EOF);
  if (
    (valid[PUBLIC_VALUE] || valid[SYSTEM_VALUE]) && is_quote(lexer->lookahead)
  ) {
    int32_t quote = lexer->lookahead;
    advance(lexer);
    bool legacy =
      take(lexer, "about:legacy-compat", false) && lexer->lookahead == quote;
    while (
      !lexer->eof(lexer) && lexer->lookahead != quote && lexer->lookahead != '>'
    )
      advance(lexer);
    bool complete = lexer->lookahead == quote;
    if (valid[PUBLIC_VALUE])
      return emit(lexer, complete ? BAD_PUBLIC_VALUE : PUBLIC_VALUE);
    return emit(lexer, complete && !legacy ? BAD_SYSTEM_VALUE : SYSTEM_VALUE);
  }
  if (valid[ID_NO_GAP] && !space(lexer->lookahead))
    return emit(lexer, is_quote(lexer->lookahead) ? ID_GAP : ID_NO_GAP);
  if (valid[ID_MISSING] && (lexer->eof(lexer) || lexer->lookahead == '>'))
    return emit(lexer, lexer->eof(lexer) ? ID_EOF : ID_MISSING);
  if (valid[ID_QUOTE_ABSENT] && (lexer->lookahead == '>' || lexer->eof(lexer)))
    return emit(lexer, lexer->eof(lexer) ? ID_QUOTE_EOF : ID_QUOTE_ABSENT);
  if (
    (valid[DOCTYPE_TRAILING] || valid[DOCTYPE_UNQUOTED]) &&
    !doctype_word_end(lexer) &&
    (!valid[DOCTYPE_UNQUOTED] || !is_quote(lexer->lookahead))
  ) {
    return faulty_lexeme(
      s,
      lexer,
      valid[DOCTYPE_UNQUOTED] ? DOCTYPE_UNQUOTED : DOCTYPE_TRAILING,
      0,
      false
    );
  }
  if (valid[ID_SINGLE_TEXT] || valid[ID_DOUBLE_TEXT] || valid[BOGUS_TEXT]) {
    int32_t quote = valid[ID_SINGLE_TEXT] ? '\''
      : valid[ID_DOUBLE_TEXT]             ? '"'
                                          : '>';
    if (
      !lexer->eof(lexer) &&
      !bad_input(lexer) &&
      lexer->lookahead != '>' &&
      lexer->lookahead != quote
    ) {
      do {
        advance(lexer);
      } while (
        !lexer->eof(lexer) &&
        !bad_input(lexer) &&
        lexer->lookahead != '>' &&
        lexer->lookahead != quote
      );
      lexer->mark_end(lexer);
      return emit(
        lexer,
        valid[BOGUS_TEXT]         ? BOGUS_TEXT
          : valid[ID_SINGLE_TEXT] ? ID_SINGLE_TEXT
                                  : ID_DOUBLE_TEXT
      );
    }
  }
  if (valid[CDATA_BEGIN]) return scan_cdata(s, lexer);
  if (valid[COMMENT_BEGIN] || valid[COMMENT_RESUME])
    return scan_comment(s, lexer, valid[COMMENT_BEGIN]);
  if (valid[PI_RESUME] || (valid[PI_BEGIN] && !space(lexer->lookahead)))
    return scan_pi(s, lexer, valid[PI_RESUME] ? PI_RESUME : PI_BEGIN);
  if (
    (valid[LOOSE_SOLIDUS] ||
      valid[SLASH_INVALID] ||
      valid[END_SOLIDUS] ||
      valid[SLASH_GT]) &&
    lexer->lookahead == '/'
  ) {
    advance(lexer);
    lexer->mark_end(lexer);
    if (lexer->eof(lexer) && valid[UNFINISHED_SOLIDUS])
      return emit(lexer, UNFINISHED_SOLIDUS);
    if (lexer->lookahead != '>')
      return valid[LOOSE_SOLIDUS] && emit(lexer, LOOSE_SOLIDUS);
    if (valid[SLASH_GT]) {
      advance(lexer);
      lexer->mark_end(lexer);
      return emit(lexer, SLASH_GT);
    }
    if (valid[END_SOLIDUS] || valid[SLASH_INVALID])
      return emit(lexer, valid[END_SOLIDUS] ? END_SOLIDUS : SLASH_INVALID);
    return false;
  }
  if (
    lexer->lookahead == '&' &&
    (valid[DATA_REFERENCE] || valid[ATTR_REFERENCE] || valid[SPACE_REFERENCE])
  ) {
    if (scan_reference(s, lexer, valid)) return true;
    if (
      valid[SPACE_REFERENCE] &&
      (document_section(s, lexer, valid, TAG_other, false, false) ||
        text_boundary(s, lexer, valid))
    )
      return true;
    unsigned token = valid[TABLE_AMP] ? TABLE_AMP
      : valid[FRAMESET_AMP]           ? FRAMESET_AMP
                                      : LITERAL_AMP;
    if (!valid[token]) return false;
    s->frameset_disallowed = true;
    return emit(lexer, token);
  }
  if (lexer->eof(lexer)) {
    if (valid[PI_EOF]) return emit(lexer, PI_EOF);
    if (valid[QUOTE_EOF]) return emit(lexer, QUOTE_EOF);
    if (valid[VALUE_EOF]) return emit(lexer, VALUE_EOF);
    if (valid[SEMICOLON_EOF]) return emit(lexer, SEMICOLON_EOF);
    if (valid[TAG_EOF]) return emit(lexer, TAG_EOF);
  }
  if (valid[SEMICOLON_ABSENT] && lexer->lookahead != ';')
    return emit(lexer, SEMICOLON_ABSENT);
  if (valid[VALUE_ABSENT] && lexer->lookahead == '>')
    return emit(lexer, VALUE_ABSENT);
  if (
    valid[HAS_ASSIGNMENT] &&
    (space(lexer->lookahead) || lexer->lookahead == '=')
  ) {
    spaces(lexer);
    return lexer->lookahead == '=' && emit(lexer, HAS_ASSIGNMENT);
  }
  if (bad_input(lexer) && (valid[NULL_SOURCE] || valid[DECODE_ERROR])) {
    if ((valid[DATA_TEXT] || valid[CDATA_END]) && lexer->lookahead != 0)
      s->frameset_disallowed = true;
    return input_issue(lexer);
  }
  if (valid[BARE_INVALID] && bad_bare(lexer->lookahead)) {
    do {
      advance(lexer);
    } while (bad_bare(lexer->lookahead));
    lexer->mark_end(lexer);
    return emit(lexer, BARE_INVALID);
  }
  if (
    valid[AFTER_TEXT] &&
    text_character(lexer, DATA_TEXT) &&
    !space(lexer->lookahead)
  ) {
    do {
      advance(lexer);
    } while (text_character(lexer, DATA_TEXT));
    lexer->mark_end(lexer);
    return emit(lexer, AFTER_TEXT);
  }
  if (valid[MISSING_ROW]) return emit(lexer, MISSING_ROW);
  if (
    (valid[TABLE_TEXT] || valid[FRAMESET_TEXT]) &&
    text_character(lexer, DATA_TEXT)
  ) {
    bool whitespace = space(lexer->lookahead);
    do {
      advance(lexer);
    } while (
      text_character(lexer, DATA_TEXT) && space(lexer->lookahead) == whitespace
    );
    lexer->mark_end(lexer);
    return emit(
      lexer,
      whitespace            ? DATA_TEXT
        : valid[TABLE_TEXT] ? TABLE_TEXT
                            : FRAMESET_TEXT
    );
  }
  for (unsigned token = DATA_TEXT; token <= BARE_TEXT; token++)
    if (valid[token] && text_character(lexer, token)) {
      do {
        if (token == DATA_TEXT && !space(lexer->lookahead))
          s->frameset_disallowed = true;
        advance(lexer);
      } while (text_character(lexer, token));
      lexer->mark_end(lexer);
      return emit(lexer, token);
    }
  return scan_structure(s, lexer, valid);
}

// Keep a rewindable view of just the source inspected by this invocation.
// The real lexer retains the lookahead dependency for incremental parsing.
typedef struct {
  TSLexer lexer;
  TSLexer *source;
  int32_t *text;
  size_t pos, end, count, capacity;
  bool failed;
} Lookahead;

static void seek(Lookahead *in, size_t pos) {
  in->pos = pos;
  in->lexer.lookahead = in->failed ? 0
    : pos < in->count              ? in->text[pos]
                                   : in->source->lookahead;
}

static bool lookahead_eof(const TSLexer *lexer) {
  const Lookahead *in = (const Lookahead *)lexer;
  return in->failed || (in->pos == in->count && in->source->eof(in->source));
}

static void lookahead_advance(TSLexer *lexer, bool skip) {
  (void)skip;
  Lookahead *in = (Lookahead *)lexer;
  if (lookahead_eof(lexer)) return;
  if (in->pos == in->count) {
    if (in->count == in->capacity) {
      void *p = grow(in->text, &in->capacity, sizeof(*in->text));
      if (!p) {
        in->failed = true;
        in->lexer.lookahead = 0;
        return;
      }
      in->text = p;
    }
    in->text[in->count++] = in->source->lookahead;
    advance(in->source);
  }
  seek(in, in->pos + 1);
}

static void lookahead_end(TSLexer *lexer) {
  Lookahead *in = (Lookahead *)lexer;
  in->end = in->pos;
}

extern const TSLanguage *tree_sitter_html(void);

static unsigned
transition(const TSLanguage *lang, TSStateId state, TSSymbol symbol) {
  if (state < lang->large_state_count)
    return lang->parse_table[(size_t)state * lang->symbol_count + symbol];
  const uint16_t *p = lang->small_parse_table +
    lang->small_parse_table_map[state - lang->large_state_count];
  unsigned groups = *p++;
  while (groups--) {
    unsigned action = *p++, n = *p++;
    for (unsigned i = 0; i < n; i++)
      if (p[i] == symbol) return action;
    p += n;
  }
  return 0;
}

// All element entries share _scoped and _element_end. Stop as soon as the
// opening frame is popped, before a reduction needs its enclosing LR states.
static TSStateId element_entry(const TSLanguage *lang) {
  TSSymbol begin = lang->external_scanner.symbol_map[BEGIN_HTML];
  for (unsigned state = 1; state < lang->state_count; state++) {
    const TSParseActionEntry *entry =
      lang->parse_actions + transition(lang, (TSStateId)state, begin);
    if (
      entry->entry.count == 1 && entry[1].action.type == TSParseActionTypeShift
    )
      return entry[1].action.shift.state;
  }
  return 0;
}

static bool lookahead_token(
  const TSLanguage *lang,
  Scanner *s,
  Lookahead *in,
  TSStateId state,
  TSSymbol *token
) {
  if (in->pos && in->pos >= in->count / 2) {
    in->count -= in->pos;
    memmove(in->text, in->text + in->pos, in->count * sizeof(*in->text));
    seek(in, 0);
  }
  size_t start = in->pos;
  in->end = start;
  const TSLexerMode *mode = &lang->lex_modes[state];
  if (mode->external_lex_state) {
    Scanner before;
    memcpy(&before, s, offsetof(Scanner, owner_cache));
    const bool *allowed = lang->external_scanner.states +
      (size_t)mode->external_lex_state * lang->external_token_count;
    if (tree_sitter_html_external_scanner_scan(s, &in->lexer, allowed)) {
      *token = lang->external_scanner.symbol_map[in->lexer.result_symbol];
      seek(in, in->end);
      return true;
    }
    if (in->failed || s->planning->failed) return false;
    memcpy(s, &before, offsetof(Scanner, owner_cache));
    seek(in, start);
    in->end = start;
  }
  if (!lang->lex_fn(&in->lexer, mode->lex_state)) return false;
  *token = in->lexer.result_symbol;
  seek(in, in->end);
  return true;
}

static bool trace_element(Scanner *s, Lookahead *in) {
  const TSLanguage *lang = tree_sitter_html();
  size_t depth = 0, capacity = 0;
  TSStateId *states = NULL;
  TSStateId state = element_entry(lang);
  TSSymbol token = 0;
  bool shifted = true;
  while (state && !in->failed && !s->planning->failed) {
    if (depth == capacity) {
      void *p = grow(states, &capacity, sizeof(*states));
      if (!p) break;
      states = p;
    }
    states[depth++] = state;
    if (shifted && !lookahead_token(lang, s, in, state, &token)) break;
    if (!s->planning->depth) break;
    const TSParseActionEntry *entry =
      lang->parse_actions + transition(lang, state, token);
    if (!entry->entry.count) break;
    // The grammar's only multiple actions are equivalent groupings of repeat.
    const TSParseAction *action = &entry[1].action;
    shifted = action->type == TSParseActionTypeShift;
    if (shifted) state = action->shift.state;
    else if (
      action->type == TSParseActionTypeReduce &&
      depth > action->reduce.child_count
    ) {
      depth -= action->reduce.child_count;
      state =
        (TSStateId)transition(lang, states[depth - 1], action->reduce.symbol);
    } else break;
  }
  ts_free(states);
  return !in->failed && !s->planning->failed && !s->planning->depth;
}

static void cache_ends(Scanner *s, const uint32_t *ends, size_t count) {
  Owners *owners = &s->owners;
  owners->previous = owners->step = 0;
  owners->offset = owners->size = 0;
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

static bool plan_owners(Scanner *s, TSLexer *lexer) {
  Lookahead input = {
    .source = lexer,
    .lexer = {
      .advance = lookahead_advance,
      .mark_end = lookahead_end,
      .eof = lookahead_eof
    }
  };
  OwnerScan plan = {.inherited = s->owners.owner};
  Scanner scan = *s;
  scan.planning = &plan;
  scan.label.prepare_owner = false;
  seek(&input, 0);
  advance(&input.lexer);
  TagName first = {0};
  bool ok = read_label(&input.lexer, &first) &&
    track_open(
      &plan,
      &first,
      end_scope(
        &scan,
        TAG_other,
        ((scan.label.frame >> TAG_BITS) & 3) != HTML_SPACE
      )
    );
  ts_free(first.overflow);
  seek(&input, 0);
  if (ok) ok = trace_element(&scan, &input);
  if (ok) {
    cache_ends(s, plan.ends, plan.count);
    if (lexer->log)
      lexer->log(lexer, "planned %u arbitrary openings", (unsigned)plan.count);
  }
  while (plan.depth) ts_free(plan.open[--plan.depth].name);
  ts_free(plan.heads);
  ts_free(plan.open);
  ts_free(plan.ends);
  ts_free(input.text);
  return ok;
}

static bool next_owner(Scanner *s, TSLexer *lexer) {
  Owners *o = &s->owners;
  if (!o->repeat) {
    if (o->offset == o->size && !plan_owners(s, lexer)) return false;
    const char *p = s->owner_cache + o->offset, *end = s->owner_cache + o->size;
    uint64_t record, extra = 0;
    if (!get_number(&p, end, (uint64_t)UINT32_MAX * 2 + 1, &record))
      return false;
    if ((record & 1) && !get_number(&p, end, UINT32_MAX - 2, &extra))
      return false;
    o->offset = (uint16_t)(p - s->owner_cache);
    uint32_t step = (uint32_t)(record >> 1);
    o->step = (step >> 1) ^ (0u - (step & 1));
    o->repeat = (record & 1) ? (uint32_t)extra + 2 : 1;
  }
  o->previous += o->step;
  o->owner = o->previous;
  if (!--o->repeat) {
    o->step = 0;
    if (o->offset == o->size) o->previous = 0;
  }
  return true;
}
