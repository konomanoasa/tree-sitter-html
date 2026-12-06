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
static bool surrogate(int32_t c) {
  return c >= 0xd800 && c <= 0xdfff;
}
static bool decode_error(int32_t c) {
  return c < 0 || surrogate(c);
}
static bool noncharacter(int32_t c) {
  return (c >= 0xfdd0 && c <= 0xfdef) || (c > 0 && (c & 0xffff) >= 0xfffe);
}
static bool control(int32_t c) {
  return (c >= 0 && c < 32) || (c >= 127 && c <= 159);
}
static int32_t normalized(int32_t c) {
  return c <= 0 || surrogate(c) ? 0xfffd : c;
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
static bool tag_close(TSLexer *lexer) {
  return lexer->eof(lexer) || lexer->lookahead == '>';
}
static bool word_end(TSLexer *lexer) {
  return tag_close(lexer) || space(lexer->lookahead);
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
// Formatting IDs use four bits. Zero means no element.
enum { FORMAT_IDS = 15 };
enum { ADOPTION_BLOCKS = 8, NOAHS_ARK = 3 };
enum Stage { IDLE, PUSHING, POPPING };
enum NamePrefix {
  AVOIDS_IGNORED_START = 1,
  AVOIDS_MISPLACED_TABLE = 2,
  START_REPAIRS = AVOIDS_IGNORED_START | AVOIDS_MISPLACED_TABLE,
  NO_END_MATCH = 4,
  CAN_MATCH_END
};
enum NameMode {
  NAME_ATTRIBUTE = 1,
  NAME_TAG,
  NAME_FRAGMENT,
  NAME_FRAGMENT_START
};
enum ElementSpace { HTML_SPACE, FOREIGN_SPACE, FOREIGN_SCOPE_BOUNDARY };
enum ResumeTag { RESUME_NONE, RESUME_INVALID, RESUME_INCOMPLETE };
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
  TAG_BYTES = (TAG_other + 7) / 8,
  FORM_NAME_WORDS = (TAG_other + 63) / 64,
  FORM_WORDS = 10,
  DENSE_NAMES = TAG_BYTES + 4 * HTML_OPEN_TAGS + TAG_other
};
typedef struct {
  uint64_t frame, form_words[FORM_WORDS];
  uint32_t save;
  uint16_t kind, fallback;
  uint8_t stage, end_id, scope_digit, following_start, form_word;
  bool matches_other, prepare_owner;
} Label;
typedef struct OwnerScan OwnerScan;
enum { OWNER_BYTES = TREE_SITTER_SERIALIZATION_BUFFER_SIZE };
typedef struct {
  uint32_t closing, owner, previous, step, repeat;
  uint16_t size, offset;
  bool prefix_match;
} Owners;

enum {
  END_CONTEXT_MASK = 63,
  FOLLOWING_SHIFT = 6,
  FOLLOWING_BITS = 7 << FOLLOWING_SHIFT,
  REBUILT_BIT = 1 << 9
};
typedef struct {
  uint64_t names;
  uint32_t open;
} FormatOrder;

typedef struct {
  uint64_t bits;
  uint32_t count;
  uint8_t period;
} FormatHints;

typedef struct {
  Owners owners;
  OwnerScan *planning;
  Label label;
  uint64_t open[TAG_other];
  uint32_t end_depth[END_ANY + 1], arbitrary_depth;
  uint8_t foreign[TAG_other], present[TAG_BYTES], region, html_end;
  uint32_t scope, form_level, form_floor;
  uint32_t foreign_level, foreign_floor;
  uint64_t form_names[FORM_NAME_WORDS];
  uint32_t displaced[FORMAT_IDS], unchecked_formats, removal_child;
  uint32_t hint_remaining, hint_skip;
  FormatHints hints;
  uint16_t hint_offset, hint_size;
  FormatOrder change_order;
  uint32_t change_skip;
  uint32_t change_left;
  uint16_t change_period, change_index, change_cycle, change_features;
  bool change_rebuilt;
  uint8_t change_key, change_phase, change_width;
  uint64_t change_contexts;
  bool hint_template;
  uint16_t displaced_names, reconstructed, listed_formats;
  uint16_t marker_ends, starts_after_clear;
  uint64_t format_order, format_context;
  uint8_t start_name_issue;
  uint8_t script, template_mode, pending_token, name_prefix, prefix_format;
  bool ignore_select, frameset_root, form_pointer, frameset_disallowed;
  bool non_quirks, detached_form, tail_allows_html;
  bool plaintext;
  bool tail_closes_html;
  bool body_ended;
  bool html_start;
  uint8_t resume_tag;
  uint32_t span_length, name_remaining;
  uint8_t name_active;
  uint8_t span_token, following_token, following_length;
  uint32_t remaining;
  uint32_t base;
  uint8_t duplicate[WINDOW_BYTES];
  char owner_cache[OWNER_BYTES];
  char hint_cache[TREE_SITTER_SERIALIZATION_BUFFER_SIZE];
  uint8_t change_pattern[TREE_SITTER_SERIALIZATION_BUFFER_SIZE];
} Scanner;

typedef struct {
  size_t offset, length;
  uint32_t index;
  const int32_t *text;
  size_t value_length;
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

enum {
  SHORT_CHANGE_TRAILER = 16,
  MAX_CHOICE_TRAILER = 5 + 5 + 3 + 2 + 2 + 2 + 1 + 8 + 2,
  MAX_STATE_PREFIX = SHORT_CHANGE_TRAILER +
    14 +
    2 * TAG_BYTES +
    DENSE_NAMES +
    4 * 5 +
    2 * 5 +
    2 +
    7 +
    8 +
    2 +
    14 * 5 +
    (END_ANY + 1) * 5 +
    26,
  MIN_CHANGE_BYTES = TREE_SITTER_SERIALIZATION_BUFFER_SIZE -
    MAX_STATE_PREFIX -
    WINDOW_BYTES -
    9
};
typedef char ScannerStateFits
  [TAG_COUNT < UINT8_MAX &&
        KIND_VOID <= UINT8_MAX &&
        MAX_STATE_PREFIX + 25 + 10 * FORM_WORDS <=
          TREE_SITTER_SERIALIZATION_BUFFER_SIZE &&
        MIN_CHANGE_BYTES + SHORT_CHANGE_TRAILER >= MAX_CHOICE_TRAILER + 8
      ? 1
      : -1];

static bool append_attribute_character(Attributes *a, int32_t c) {
  if (a->length == a->capacity) {
    void *p = grow(a->text, &a->capacity, sizeof(*a->text));
    if (!p) return false;
    a->text = p;
  }
  a->text[a->length++] = c;
  return true;
}

static bool read_name(Attributes *a, TSLexer *lexer) {
  size_t offset = a->length;
  while (
    !lexer->eof(lexer) &&
    !tag_end(lexer->lookahead) &&
    (lexer->lookahead != '=' || a->length == offset)
  ) {
    if (!append_attribute_character(a, fold(normalized(lexer->lookahead))))
      return false;
    advance(lexer);
  }
  if (a->count == a->name_capacity) {
    void *p = grow(a->names, &a->name_capacity, sizeof(*a->names));
    if (!p) return false;
    a->names = p;
  }
  a->names[a->count] =
    (Name){offset, a->length - offset, (uint32_t)a->count, NULL, 0};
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
    while (!word_end(lexer)) advance(lexer);
  }
}

static bool next_attribute(TSLexer *lexer) {
  spaces(lexer);
  while (lexer->lookahead == '/') {
    advance(lexer);
    spaces(lexer);
  }
  return !tag_close(lexer);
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

static bool plan_duplicates(Scanner *s, TSLexer *lexer, bool first) {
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

static int entity_index(const char *name, bool exact) {
  size_t length = strlen(name) + exact;
  size_t lo = 0, hi = sizeof(entities) / sizeof(*entities);
  while (lo < hi) {
    size_t mid = lo + (hi - lo) / 2;
    int cmp = strncmp(name, entities[mid], length);
    if (!cmp) return (int)mid;
    if (cmp < 0) hi = mid;
    else lo = mid + 1;
  }
  return -1;
}

static bool has_entity(const char *name, bool exact) {
  return entity_index(name, exact) >= 0;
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

static uint32_t numeric_character(uint32_t value) {
  static const uint16_t controls[] = {
    0x20ac,
    0x81,
    0x201a,
    0x192,
    0x201e,
    0x2026,
    0x2020,
    0x2021,
    0x2c6,
    0x2030,
    0x160,
    0x2039,
    0x152,
    0x8d,
    0x17d,
    0x8f,
    0x90,
    0x2018,
    0x2019,
    0x201c,
    0x201d,
    0x2022,
    0x2013,
    0x2014,
    0x2dc,
    0x2122,
    0x161,
    0x203a,
    0x153,
    0x9d,
    0x17e,
    0x178
  };
  if (value >= 0x80 && value <= 0x9f) return controls[value - 0x80];
  return !value || value > 0x10ffff || surrogate((int32_t)value) ? 0xfffd
                                                                 : value;
}

// Decode after finding the delimiter so reference output cannot start a token.
static size_t decode_attribute(int32_t *text, size_t length) {
  size_t out = 0;
  for (size_t i = 0; i < length;) {
    int32_t c = text[i++];
    if (c == '&' && i < length) {
      size_t j = i;
      if (text[j] == '#') {
        j++;
        bool hex = j < length && fold(text[j]) == 'x';
        j += hex;
        size_t start = j;
        uint32_t value = 0;
        while (j < length) {
          int digit = digit_value(text[j], hex);
          if (digit < 0) break;
          if (value <= 0x10ffff)
            value = value * (hex ? 16u : 10u) + (unsigned)digit;
          j++;
        }
        if (j > start) {
          c = (int32_t)numeric_character(value);
          i = j + (j < length && text[j] == ';');
        }
      } else {
        char name[40];
        int found = -1;
        size_t end = j;
        while (
          j < length &&
          j - i + 1 < sizeof(name) &&
          (alnum_ascii(text[j]) || text[j] == ';')
        ) {
          name[j - i] = (char)text[j];
          name[++j - i] = 0;
          int index = entity_index(name, true);
          if (index >= 0) {
            found = index;
            end = j;
          }
          if (text[j - 1] == ';') break;
        }
        if (
          found >= 0 &&
          (text[end - 1] == ';' ||
            end == length ||
            !(alnum_ascii(text[end]) || text[end] == '='))
        ) {
          i = end;
          c = (int32_t)entity_values[found][0];
          if (entity_values[found][1]) {
            text[out++] = c;
            c = (int32_t)entity_values[found][1];
          }
        }
      }
    }
    text[out++] = c;
  }
  return out;
}

static bool formatting_attributes(Attributes *a, TSLexer *lexer) {
  while (next_attribute(lexer)) {
    if (!read_name(a, lexer)) return false;
    spaces(lexer);
    if (lexer->lookahead != '=') continue;
    advance(lexer);
    spaces(lexer);
    int32_t quote = is_quote(lexer->lookahead) ? lexer->lookahead : 0;
    if (quote) advance(lexer);
    size_t start = a->length;
    while (
      !lexer->eof(lexer) &&
      (quote ? lexer->lookahead != quote : !word_end(lexer))
    ) {
      int32_t c = normalized(lexer->lookahead);
      advance(lexer);
      if (c == 13) {
        if (lexer->lookahead == 10) advance(lexer);
        c = 10;
      }
      if (!append_attribute_character(a, c)) return false;
    }
    size_t n = decode_attribute(a->text + start, a->length - start);
    a->names[a->count - 1].value_length = n;
    a->length = start + n;
    if (quote && !lexer->eof(lexer)) advance(lexer);
  }
  for (size_t i = 0; i < a->count; i++)
    a->names[i].text = a->text + a->names[i].offset;
  if (a->count > 1) qsort(a->names, a->count, sizeof(*a->names), compare_names);
  size_t kept = 0;
  for (size_t i = 0; i < a->count; i++) {
    if (kept && same_name(&a->names[kept - 1], &a->names[i])) continue;
    a->names[kept++] = a->names[i];
  }
  a->count = kept;
  return true;
}

static bool same_attributes(const Attributes *a, const Attributes *b) {
  if (a->count != b->count) return false;
  for (size_t i = 0; i < a->count; i++) {
    const Name *x = &a->names[i], *y = &b->names[i];
    if (
      !same_name(x, y) ||
      x->value_length != y->value_length ||
      memcmp(
        x->text + x->length,
        y->text + y->length,
        x->value_length * sizeof(int32_t)
      )
    )
      return false;
  }
  return true;
}

static bool space_number(ReferenceNumber number) {
  return number.length && number.value <= 32 && space((int32_t)number.value);
}

static unsigned number_kind(uint32_t value, bool extendable) {
  if (!value) return extendable ? REF_NULL_PREFIX : REF_NULL;
  if (value > 0x10ffff) return REF_LARGE;
  int32_t c = (int32_t)value;
  if (surrogate(c)) return extendable ? REF_SURROGATE_PREFIX : REF_SURROGATE;
  if (noncharacter(c))
    return extendable ? REF_NONCHARACTER_PREFIX : REF_NONCHARACTER;
  if (control(c) && c != '\t' && c != '\n' && c != '\f')
    return extendable ? REF_CONTROL_PREFIX : REF_CONTROL;
  return REF_DIGITS;
}

static bool template_table_rules(const Scanner *s) {
  return s->template_mode == TEMPLATE_TABLE ||
    s->template_mode == TEMPLATE_GROUP ||
    s->template_mode == TEMPLATE_ROW;
}

static bool body_characters(const Scanner *s, const bool *valid) {
  return valid[DATA_TEXT] || (valid[AFTER_TEXT] && !s->frameset_root);
}

static bool in_body_characters(const Scanner *s, const bool *valid) {
  return !s->region || valid[BEGIN_HTML] || valid[BEGIN_MATH_TEXT];
}

enum TableTextMode {
  ORDINARY_TEXT,
  MISPLACED_NONSPACE,
  MISPLACED_ALL,
  REPAIRABLE_RUN
};

static bool buffers_table_text(const Scanner *s, const bool *valid) {
  return valid[TABLE_BLANK_RUN] &&
    (!valid[BEGIN_TEMPLATE] || template_table_rules(s));
}

static enum TableTextMode table_text_mode(const Scanner *s, const bool *valid) {
  if (valid[TABLE_RUN_END]) {
    if (valid[TABLE_TEXT]) return MISPLACED_ALL;
    if (valid[SPACE_PREFIX_TEXT]) return REPAIRABLE_RUN;
    return ORDINARY_TEXT;
  }
  if (
    valid[TABLE_TEXT] &&
    valid[BEGIN_TEMPLATE] &&
    s->template_mode == TEMPLATE_COLUMNS
  )
    return MISPLACED_NONSPACE;
  return ORDINARY_TEXT;
}

static bool can_complete_space(ReferenceNumber number) {
  const unsigned blanks[] = {'\t', '\n', '\f', '\r', ' '};
  for (size_t i = 0; i < sizeof(blanks) / sizeof(*blanks); i++)
    if (number.value == blanks[i] / number.radix) return true;
  return false;
}

static unsigned table_character_run(TSLexer *lexer) {
  while (!lexer->eof(lexer)) {
    int32_t c = lexer->lookahead;
    if (space(c) || !c || decode_error(c)) {
      advance(lexer);
      continue;
    }
    if (lexer->lookahead == '<') {
      advance(lexer);
      if (
        alpha(lexer->lookahead) ||
        lexer->lookahead == '!' ||
        lexer->lookahead == '?'
      )
        break;
      if (lexer->lookahead == '/') {
        advance(lexer);
        if (lexer->lookahead == '>') {
          advance(lexer);
          continue;
        }
        if (!lexer->eof(lexer)) break;
      }
      return lexer->eof(lexer) ? TABLE_PREFIX_RUN : TABLE_MIXED_RUN;
    }
    if (lexer->lookahead != '&') return TABLE_MIXED_RUN;
    advance(lexer);
    if (lexer->lookahead == '#') {
      ReferenceNumber number = reference_number(lexer);
      if (!space_number(number))
        return lexer->eof(lexer) && can_complete_space(number)
          ? TABLE_PREFIX_RUN
          : TABLE_MIXED_RUN;
      if (lexer->lookahead == ';') advance(lexer);
    } else {
      char name[sizeof("NewLine;")] = {0};
      size_t n = 0;
      while (alnum_ascii(lexer->lookahead) && n < sizeof(name) - 2) {
        name[n++] = (char)lexer->lookahead;
        advance(lexer);
      }
      if (lexer->eof(lexer) && space_entity(name, false))
        return TABLE_PREFIX_RUN;
      if (lexer->lookahead != ';') return TABLE_MIXED_RUN;
      name[n] = ';';
      if (!space_entity(name, true)) return TABLE_MIXED_RUN;
      advance(lexer);
    }
  }
  return TABLE_BLANK_RUN;
}

static bool
text_boundary(Scanner *s, TSLexer *lexer, const bool *valid, bool unfinished);

// A reference that can still become whitespace keeps the issue incomplete.
static void reconstruct_formats(Scanner *s);

static bool space_prefix_marker(Scanner *s, TSLexer *lexer, const bool *valid) {
  if (valid[DOCTYPE_EOF]) return emit(lexer, DOCTYPE_EOF);
  if (valid[TRAILING_PREFIX]) return emit(lexer, TRAILING_PREFIX);
  return valid[HEAD_NOSCRIPT_BOUNDARY] && text_boundary(s, lexer, valid, true);
}

static bool scan_reference(
  Scanner *s,
  TSLexer *lexer,
  const bool *valid,
  enum TableTextMode table
) {
  advance(lexer);
  uint32_t length = 0;
  unsigned kind;
  unsigned following_token = 0;
  bool whitespace = false;
  bool space_prefix = false;
  bool space_text = valid[SPACE_PREFIX_TEXT] &&
    (table == MISPLACED_NONSPACE ||
      table == REPAIRABLE_RUN ||
      valid[FRAMESET_TEXT]);
  if (lexer->lookahead == '#') {
    ReferenceNumber number = reference_number(lexer);
    length = number.length;
    whitespace = space_number(number);
    space_prefix =
      lexer->eof(lexer) && !whitespace && can_complete_space(number);
    if (space_prefix && space_prefix_marker(s, lexer, valid)) return true;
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
        if (has_entity(prefix, true)) legacy = length + 1;
      }
      advance(lexer);
      length++;
    }
    if (
      lexer->eof(lexer) &&
      length < sizeof(prefix) &&
      space_entity(prefix, false)
    ) {
      if (space_prefix_marker(s, lexer, valid)) return true;
      unsigned token = space_text ? SPACE_PREFIX_TEXT
        : valid[AFTER_TEXT]       ? AFTER_TEXT
                                  : 0;
      if (token) {
        lexer->mark_end(lexer);
        return emit(lexer, token);
      }
    }
    if (!length) return false;
    if (legacy == length) following = lexer->lookahead;
    bool complete = false;
    if (length < sizeof(prefix) - 1 && lexer->lookahead == ';') {
      prefix[length] = ';';
      prefix[length + 1] = '\0';
      complete = has_entity(prefix, true);
      whitespace = space_entity(prefix, true);
    }
    if (complete) kind = REF_NAME;
    else if (legacy) {
      if (valid[ATTR_REFERENCE] && (alnum_ascii(following) || following == '='))
        return false;
      if (
        legacy < length &&
        length <= sizeof(prefix) - 2 &&
        lexer->eof(lexer) &&
        has_entity(prefix, false)
      )
        following_token = SEMICOLON_EOF;
      kind = REF_NAME;
      length = legacy;
    } else if (lexer->lookahead == ';') kind = REF_UNKNOWN;
    else return false;
  }
  unsigned begin = valid[ATTR_REFERENCE]   ? ATTR_REFERENCE
    : whitespace && valid[SPACE_REFERENCE] ? SPACE_REFERENCE
    : table == REPAIRABLE_RUN || (space_prefix && space_text)
    ? SPACE_PREFIX_REFERENCE
    : table == MISPLACED_ALL || (table == MISPLACED_NONSPACE && !whitespace)
    ? TABLE_REFERENCE
    : !whitespace && valid[FRAMESET_REFERENCE] ? FRAMESET_REFERENCE
                                               : DATA_REFERENCE;
  if (!valid[begin]) return false;
  if (
    begin == DATA_REFERENCE &&
    in_body_characters(s, valid) &&
    !valid[TABLE_RUN_END]
  )
    reconstruct_formats(s);
  if (!whitespace && body_characters(s, valid)) s->frameset_disallowed = true;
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

static unsigned source_problem(TSLexer *lexer) {
  int32_t c = lexer->lookahead;
  if (lexer->eof(lexer)) return 0;
  if (!c) return NULL_SOURCE;
  if (decode_error(c)) return DECODE_ERROR;
  if (noncharacter(c)) return NONCHARACTER_SOURCE;
  if (control(c) && !space(c)) return CONTROL_SOURCE;
  return 0;
}
static bool bad_input(TSLexer *lexer) {
  return source_problem(lexer) != 0;
}
static bool input_issue(TSLexer *lexer, unsigned token) {
  do {
    advance(lexer);
  } while (source_problem(lexer) == token);
  lexer->mark_end(lexer);
  return emit(lexer, token);
}
static bool
misplaced_input(unsigned problem, const bool *valid, enum TableTextMode table) {
  switch (problem) {
    case NULL_SOURCE:
      return valid[FRAMESET_TEXT] ||
        (table == MISPLACED_NONSPACE && valid[BEGIN_TEMPLATE]);
    case CONTROL_SOURCE:
    case NONCHARACTER_SOURCE:
      return table != ORDINARY_TEXT || valid[FRAMESET_TEXT];
    default:
      return false;
  }
}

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
    if (tail == 0x3c212d2d && !tag_close(lexer)) {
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
  while (!tag_close(lexer)) {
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

static bool closes_p(const Scanner *s, enum Tag t) {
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
      return true;
    case TAG_table:
      return s->non_quirks;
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
static bool omitted_before(
  const Scanner *s,
  enum Tag current,
  enum Tag next,
  bool closing,
  bool eof
) {
  if (closing && current == next) return false;
  switch (current) {
    case TAG_li:
      return eof || closing || next == TAG_li;
    case TAG_dt:
    case TAG_dd:
      return (!closing && (next == TAG_dt || next == TAG_dd)) ||
        ((eof || closing) && current == TAG_dd);
    case TAG_p:
      return eof || closing || closes_p(s, next);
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
      return closing || eof || table_structure(next);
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
  bool hyphen, unfinished;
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
  name->unfinished = lexer->eof(lexer);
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
typedef struct {
  Attributes attributes;
  enum Tag tag;
  size_t depth, markers, count, capacity;
  unsigned equal;
  uint16_t ancestors;
  bool consumed, adoption;
  size_t first_block, children, removal_child, written[FORMAT_IDS];
  uint32_t special_depth;
  bool *entries;
  uint64_t *keys;
  size_t key_count, key_capacity;
} FormattingProbe;

typedef struct {
  Attributes attrs;
  enum Tag tag;
  size_t serial, written, owner, block_count, previous_hash;
  uint64_t hash;
  uint32_t special_depth, normal_depth;
  bool open;
} FormatEntry;

typedef struct {
  uint16_t features;
  uint8_t result, correction;
} FormatDecision;

typedef struct {
  size_t first, last;
} FormatRange;

typedef struct {
  FormatEntry *entries;
  FormatRange *frames;
  size_t frame_capacity, serial, names[FORMAT_IDS], *heads;
  size_t *blocks, block_count, block_capacity;
  size_t count, capacity, depth, floor, shadow_depth;
  unsigned char *ends;
  size_t end_count, end_capacity, needed;
  uint32_t ordinal, first_change;
  FormatDecision *changes;
  size_t change_count, change_capacity, last_change;
  FormatOrder initial_order, order;
  uint32_t order_start, order_end;
  bool tried_order;
  uint16_t ambiguous, stale;
  bool nested_change, finished, rebuilt;
} FormatForecast;

struct OwnerScan {
  FormattingProbe *probe;
  FormatForecast *forecast;
  OpenName *open;
  size_t *heads;
  size_t depth, open_capacity;
  uint32_t *ends;
  size_t count, capacity;
  uint32_t inherited;
  bool failed, prefix_match;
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

// Above FORMAT_ENDED, count ends consumed while the block keeps this frame in the CST.
#define FORMAT_ENDED (((uint64_t)UINT32_MAX + 2) * 2)
static unsigned formatting_id(enum Tag tag);

static uint64_t end_scope(const Scanner *s, enum Tag tag, bool foreign) {
  enum EndScope rule = foreign ? END_FOREIGN : tags[tag].end_scope;
  if (!foreign && rule == END_NORMAL && formatting_id(tag)) rule = END_SPECIAL;
  return ((uint64_t)s->end_depth[rule] + 1) * 2 + foreign;
}

static bool across_detached_form(const Scanner *s) {
  return s->detached_form &&
    s->foreign_level &&
    s->end_depth[END_FOREIGN] == s->foreign_level;
}

static bool in_end_scope(const Scanner *s, enum Tag tag, uint64_t saved) {
  if ((saved & 1) && across_detached_form(s))
    return saved >= ((uint64_t)s->foreign_floor + 1) * 2 + 1 &&
      saved <= end_scope(s, tag, true);
  if (
    s->detached_form &&
    tags[tag].end_scope == END_SPECIAL &&
    !(saved & 1) &&
    s->end_depth[END_SPECIAL] == s->form_level
  )
    return saved >= ((uint64_t)s->form_floor + 1) * 2 &&
      saved <= end_scope(s, tag, false);
  return saved == end_scope(s, tag, (saved & 1) != 0);
}
static bool open_in_scope(const Scanner *s, enum Tag tag) {
  if (s->listed_formats && (s->listed_formats & (1u << formatting_id(tag))))
    return s->open[tag] && s->open[tag] < FORMAT_ENDED;
  return in_end_scope(s, tag, s->open[tag]);
}

static void set_open(Scanner *s, enum Tag tag, bool html, uint64_t value) {
  if (html) s->open[tag] = value;
  else s->foreign[tag] = (uint8_t)value;
  uint8_t bit = (uint8_t)(1u << (tag % 8));
  if (s->open[tag] || s->foreign[tag]) s->present[tag / 8] |= bit;
  else s->present[tag / 8] &= (uint8_t)~bit;
}

// Use a foreign subtree ID distinct from every live name. Restore entries from the grammar stack.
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
  if (!plan->depth) return false;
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

static bool extends_name(const TagName *name, enum Tag tag) {
  const char *candidate = tags[tag].name;
  return name->size < strlen(candidate) &&
    !memcmp(label_bytes(name), candidate, name->size);
}

static bool arbitrary_end_prefix(Scanner *s, const TagName *name) {
  if (s->owners.prefix_match) return true;
  OwnerScan *plan = s->planning;
  if (plan) {
    for (size_t i = plan->depth; i; i--) {
      const OpenName *open = &plan->open[i - 1];
      if (
        name->size < open->size &&
        in_end_scope(s, TAG_other, open->scope) &&
        !memcmp(label_bytes(name), open->name, name->size)
      ) {
        plan->prefix_match = true;
        return true;
      }
    }
  }
  return false;
}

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
    quote ? !lexer->eof(lexer) && lexer->lookahead != quote : !word_end(lexer)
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

static bool heading(enum Tag tag) {
  return tag >= TAG_h1 && tag <= TAG_h6;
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
  if (name->tag == TAG_form) return KIND_FORM;
  if (heading(name->tag)) return KIND_HEADING;
  if (name->tag == TAG_a) return KIND_ANCHOR;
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
  FORMATTING_ANCHOR = 256,
  BUTTON = 512,
  SELECT = 1024,
  TABLE_BREAKOUT = 2048,
  TABLE_BODY = 4096,
  IN_RUBY = 8192,
  IMPLIED_END = 1u << 14,
  IMPLIED_OPTGROUP = 2u << 14,
  IMPLIED_RTC = 3u << 14,
  IMPLIED_MASK = 3u << 14,
  CURRENT_RUBY = 1u << 16,
  SELECT_OPTION = 1u << 17,
  SELECT_OPTGROUP = 1u << 18,
  FORM_HIDES_LIST = 1u << 19,
  FORMAT_SHIFT = 20,
  FORMAT_MASK = 15u << FORMAT_SHIFT,
  FORMAT_BLOCK = 1u << 24,
  FORMAT_INLINE = 1u << 25,
  SCOPE_MASK = (FORMAT_INLINE << 1) - 1,
  DEFAULT_SCOPE = PARAGRAPH | BUTTON | SELECT | IN_RUBY,
  TABLE_SCOPE = IN_TABLE | TABLE_BODY | TABLE_BREAKOUT | CELL | ROW | GROUP
};

static const enum Tag formatting_tags[FORMAT_IDS] = {
  TAG_other,
  TAG_a,
  TAG_b,
  TAG_big,
  TAG_code,
  TAG_em,
  TAG_font,
  TAG_i,
  TAG_nobr,
  TAG_s,
  TAG_small,
  TAG_strike,
  TAG_strong,
  TAG_tt,
  TAG_u
};

static enum Tag scoped_format(unsigned scope) {
  unsigned id = (scope & FORMAT_MASK) >> FORMAT_SHIFT;
  return id < FORMAT_IDS ? formatting_tags[id] : TAG_other;
}

static unsigned formatting_id(enum Tag tag) {
  for (unsigned i = 1; i < FORMAT_IDS; i++)
    if (formatting_tags[i] == tag) return i;
  return 0;
}

// Adoption pops the inline element, but its range lasts until its descendants unwind.
static unsigned ended_formats(const Scanner *s) {
  unsigned ended = 0;
  for (unsigned id = 1; id < FORMAT_IDS; id++)
    ended += s->open[formatting_tags[id]] >= FORMAT_ENDED;
  return ended;
}

// Store displaced names newest first. Each frame separates inherited and newly displaced entries.
static void insert_displaced(Scanner *s, unsigned id, uint16_t earlier) {
  uint64_t order = s->format_order, result = 0;
  unsigned shift = 0;
  uint16_t kept = 0;
  bool inserted = false;
  while (order) {
    unsigned next = order & 15u;
    order >>= 4;
    uint16_t bit = (uint16_t)(1u << next);
    if (
      !next ||
      next >= FORMAT_IDS ||
      next == id ||
      !(s->displaced_names & bit) ||
      (kept & bit)
    )
      continue;
    kept |= bit;
    if (!inserted && (earlier & (1u << next))) {
      result |= (uint64_t)id << shift;
      shift += 4;
      inserted = true;
    }
    result |= (uint64_t)next << shift;
    shift += 4;
  }
  if (!inserted) result |= (uint64_t)id << shift;
  s->format_order = result;
}

static uint16_t older_formats(const Scanner *s, unsigned id) {
  uint64_t order = s->format_order;
  while (order && (order & 15) != id) order >>= 4;
  uint16_t older = 0;
  while (order >>= 4) older |= (uint16_t)(1u << (order & 15));
  return older & s->displaced_names;
}

static uint16_t younger_formats(const Scanner *s, unsigned id) {
  uint16_t younger = 0;
  for (
    uint64_t order = s->format_order; order && (order & 15) != id; order >>= 4
  )
    younger |= (uint16_t)(1u << (order & 15));
  return younger & s->reconstructed;
}

// Each lane identifies reconstructed entries below a written element after
// the last special element, below a special element, or below an element that
// bounds the default scope, respectively.
static uint64_t format_lanes(uint16_t names) {
  return (uint64_t)names * UINT64_C(0x100010001);
}

static bool written_above_copy(const Scanner *s, unsigned id) {
  uint64_t bit = UINT64_C(1) << id;
  return (s->format_context & bit) && !((s->format_context >> 32) & bit);
}

static unsigned format_context_word(enum Tag tag, bool html) {
  if (html && tag == TAG_form) return 2 + FORM_NAME_WORDS;
  return html && formatting_id(tag) ? 1 : 0;
}

static void close_displaced(Scanner *s, unsigned id) {
  uint16_t bit = (uint16_t)(1u << id);
  if (s->reconstructed & bit)
    s->reconstructed &= (uint16_t)~younger_formats(s, id);
  if (!--s->displaced[id]) {
    s->displaced_names &= (uint16_t)~bit;
    s->reconstructed &= (uint16_t)~bit;
    if (!s->displaced_names) s->format_order = 0;
  }
  s->format_context &= format_lanes(s->reconstructed);
}

static const enum Tag formatting_markers[] = {
  TAG_applet,
  TAG_marquee,
  TAG_object,
  TAG_template,
  TAG_td,
  TAG_th,
  TAG_caption
};

static bool formatting_marker(enum Tag tag) {
  for (
    size_t i = 0; i < sizeof(formatting_markers) / sizeof(*formatting_markers);
    i++
  )
    if (formatting_markers[i] == tag) return true;
  return false;
}

static FormatForecast *format_forecast(const Scanner *s) {
  return s->planning ? s->planning->forecast : NULL;
}

static void attach_format(FormatForecast *f, size_t depth, size_t serial) {
  FormatRange *r = &f->frames[depth - 1];
  if (!r->first || r->first > serial) r->first = serial;
  if (r->last < serial) r->last = serial;
}

static uint16_t copies_above(const Scanner *s) {
  uint64_t lanes = s->format_context;
  return s->reconstructed & (uint16_t)~(lanes | lanes >> 16 | lanes >> 32);
}

static bool adopted_at_level(const Scanner *s, unsigned id, uint64_t level) {
  return (s->listed_formats & (1u << id)) &&
    s->open[formatting_tags[id]] == level;
}

static bool current_is_copy(const Scanner *s) {
  if (copies_above(s)) return true;
  if ((s->scope & FORMAT_BLOCK) && s->listed_formats) {
    uint64_t level = end_scope(s, TAG_b, false);
    for (unsigned id = 1; id < FORMAT_IDS; id++)
      if (adopted_at_level(s, id, level)) return true;
  }
  return false;
}

static void pop_copies(Scanner *s) {
  FormatForecast *f = format_forecast(s);
  if (f)
    for (FormatEntry *e = f->entries + f->floor; e < f->entries + f->count; e++)
      if (!e->written && e->open && e->owner == f->depth) e->open = false;
  s->reconstructed &= (uint16_t)~copies_above(s);
  s->format_context &= format_lanes(s->reconstructed);
}

static void reconstruct_formats(Scanner *s) {
  s->reconstructed = s->displaced_names;
  if (!s->planning && s->change_order.names && !s->change_skip)
    s->change_order.open = UINT32_MAX;
  FormatForecast *f = format_forecast(s);
  if (!f) {
    if (
      !s->planning && s->displaced_names && (s->change_features & REBUILT_BIT)
    )
      s->change_rebuilt = true;
    return;
  }
  if (s->displaced_names) f->rebuilt = true;
  if (f->order.names) f->order.open = UINT32_MAX;
  for (size_t i = f->count; i > f->floor; i--) {
    FormatEntry *e = &f->entries[i - 1];
    if (e->open) break;
    e->open = true;
    e->owner = f->depth;
    attach_format(f, f->depth, e->serial);
    e->block_count = f->block_count;
    e->special_depth = s->end_depth[END_SPECIAL];
    e->normal_depth = s->end_depth[END_NORMAL];
  }
}

static size_t after_format_serial(const FormatForecast *f, size_t serial) {
  size_t lo = 0, hi = f->count;
  while (lo < hi) {
    size_t mid = lo + (hi - lo) / 2;
    if (f->entries[mid].serial <= serial) lo = mid + 1;
    else hi = mid;
  }
  return lo;
}

static uint64_t format_key(size_t marker, enum Tag tag, const Attributes *a) {
  uint64_t hash = (uint64_t)marker * TAG_COUNT + tag;
  for (size_t i = 0; i < a->count; i++) {
    const Name *name = &a->names[i];
    hash = (hash ^ name->length) * UINT64_C(1099511628211);
    hash = (hash ^ name->value_length) * UINT64_C(1099511628211);
    for (size_t j = 0; j < name->length + name->value_length; j++)
      hash = (hash ^ (uint32_t)name->text[j]) * UINT64_C(1099511628211);
  }
  return hash;
}

static void index_format(FormatForecast *f, FormatEntry *e) {
  size_t *head = &f->heads[e->hash & (f->capacity - 1)];
  e->previous_hash = *head;
  *head = e->serial;
}

static void forecast_remove(FormatForecast *f, FormatEntry *e) {
  if ((size_t)(e - f->entries) < f->floor) f->floor--;
  unsigned id = formatting_id(e->tag);
  f->names[id]--;
  if (id && f->heads) {
    size_t *link = &f->heads[e->hash & (f->capacity - 1)];
    while (*link != e->serial)
      link = &f->entries[after_format_serial(f, *link) - 1].previous_hash;
    *link = e->previous_hash;
  }
  ts_free(e->attrs.names);
  ts_free(e->attrs.text);
  f->count--;
  memmove(e, e + 1, (size_t)(f->entries + f->count - e) * sizeof(*e));
}

static bool forecast_open(Scanner *s, enum Tag tag, bool html, TSLexer *lexer) {
  FormatForecast *f = format_forecast(s);
  if (f->depth >= f->frame_capacity) {
    FormatRange *frames = grow(f->frames, &f->frame_capacity, sizeof(*frames));
    if (!frames) return false;
    if (f->depth == 1) frames[0] = (FormatRange){0};
    f->frames = frames;
  }
  f->frames[f->depth] = (FormatRange){0};
  f->depth++;
  if (html && tags[tag].special) {
    if (f->block_count == f->block_capacity) {
      void *p = grow(f->blocks, &f->block_capacity, sizeof(*f->blocks));
      if (!p) return false;
      f->blocks = p;
    }
    f->blocks[f->block_count++] = f->depth;
  }
  if (!html || (!formatting_id(tag) && !formatting_marker(tag))) return true;
  if (f->count == f->capacity) {
    void *p = grow(f->entries, &f->capacity, sizeof(*f->entries));
    if (!p) return false;
    f->entries = p;
    if (f->count) {
      ts_free(f->heads);
      f->heads = ts_calloc(f->capacity, sizeof(*f->heads));
      if (!f->heads) return false;
      for (size_t i = 0; i < f->count; i++)
        if (formatting_id(f->entries[i].tag)) index_format(f, &f->entries[i]);
    }
  }
  FormatEntry *e = &f->entries[f->count++];
  *e = (FormatEntry){
    .tag = tag,
    .serial = ++f->serial,
    .written = f->depth,
    .open = true
  };
  attach_format(f, f->depth, e->serial);
  f->names[formatting_id(tag)]++;
  e->normal_depth = s->end_depth[END_NORMAL];
  e->block_count = f->block_count;
  e->special_depth = s->end_depth[END_SPECIAL];
  if (formatting_marker(tag)) {
    f->floor = f->count;
    return true;
  }
  for (size_t i = f->count - 1; i > f->floor; i--) {
    FormatEntry *older = &f->entries[i - 1];
    if (older->tag == tag) {
      if (!older->written && older->open) {
        f->ambiguous |= (uint16_t)(1u << formatting_id(tag));
        if (!f->shadow_depth) f->shadow_depth = f->depth;
      }
      break;
    }
  }
  if (!formatting_attributes(&e->attrs, lexer)) return false;
  size_t marker = f->floor ? f->entries[f->floor - 1].serial : 0;
  e->hash = format_key(marker, tag, &e->attrs);
  if (f->heads) index_format(f, e);
  unsigned equal = 0;
  size_t candidate = e->previous_hash;
  for (size_t i = f->count - 1; i > f->floor;) {
    if (f->heads) {
      if (candidate <= marker) break;
      i = after_format_serial(f, candidate);
    }
    FormatEntry *older = &f->entries[i - 1];
    candidate = older->previous_hash;
    i--;
    if (
      older->tag == tag &&
      older->hash == e->hash &&
      same_attributes(&older->attrs, &e->attrs) &&
      ++equal == NOAHS_ARK
    ) {
      if (!older->written) f->ambiguous |= (uint16_t)(1u << formatting_id(tag));
      forecast_remove(f, older);
      break;
    }
  }
  return true;
}

static void forecast_pop(
  FormatForecast *f,
  unsigned finish,
  bool removed,
  bool clear_marker
) {
  if (clear_marker && f->floor) {
    size_t marker = f->floor - 1;
    while (f->count > marker) forecast_remove(f, &f->entries[f->count - 1]);
    while (f->floor && !formatting_marker(f->entries[f->floor - 1].tag))
      f->floor--;
  }
  // Creation serials stay ordered after erasure, so search only this frame's serial range.
  FormatRange range = f->frames ? f->frames[f->depth - 1] : (FormatRange){0};
  size_t last = range.last ? after_format_serial(f, range.last) : 0;
  for (size_t i = last; i > 0 && f->entries[i - 1].serial >= range.first; i--) {
    FormatEntry *e = &f->entries[i - 1];
    if (e->written == f->depth) {
      if (formatting_marker(e->tag)) {
        // A stack pop leaves the marker visible to later end tags.
        e->written = 0;
        for (unsigned id = 0; id < FORMAT_IDS; id++)
          if (f->names[id]) f->stale |= (uint16_t)(1u << id);
      } else if (finish != MISSING_END) forecast_remove(f, e);
      else {
        e->written = 0;
        e->open = false;
      }
    } else if (!e->written && e->open && e->owner == f->depth) {
      if (removed) {
        e->owner--;
        if (e->owner) attach_format(f, e->owner, e->serial);
      } else e->open = false;
    }
  }
  if (f->block_count && f->blocks[f->block_count - 1] == f->depth)
    f->block_count--;
  if (f->shadow_depth == f->depth) f->shadow_depth = 0;
  f->depth--;
}

static FormatEntry *forecast_entry(FormatForecast *f, enum Tag tag) {
  for (size_t i = f->count; i > f->floor; i--) {
    FormatEntry *e = &f->entries[i - 1];
    if (e->tag == tag) return e;
  }
  return NULL;
}

static unsigned
ordered_end(FormatOrder *order, unsigned id, const uint32_t *counts) {
  if (!counts[id]) return STRAY_END;
  unsigned frequency[FORMAT_IDS] = {0}, width = 0;
  for (uint64_t names = order->names; names; names >>= 4) {
    frequency[names & 15]++;
    width++;
  }
  if (!frequency[id]) return STRAY_END;

  uint32_t seen[FORMAT_IDS] = {0};
  unsigned slot = 0;
  uint64_t selected = 0, top = 0;
  for (uint64_t names = order->names; names; names >>= 4) {
    unsigned name = (unsigned)(names & 15);
    slot++;
    if (++seen[name] > counts[name]) continue;
    uint64_t last =
      slot + (uint64_t)width * ((counts[name] - seen[name]) / frequency[name]);
    if (name == id && last > selected) selected = last;
    if (last > order->open) {
      if (slot > order->open) continue;
      last = slot + width * ((order->open - slot) / width);
    }
    if (last > top) top = last;
  }
  if (!selected || selected > top) return STRAY_END;
  order->open = (uint32_t)(selected - 1);
  return selected == top ? RECONSTRUCTED_END : NESTED_ELEMENT;
}

static FormatOrder reconstructed_order(const FormatForecast *f) {
  uint64_t names = 0;
  uint16_t periods = UINT16_MAX;
  uint32_t count = 0;
  for (size_t i = f->floor; i < f->count; i++) {
    const FormatEntry *e = &f->entries[i];
    if (e->written || !e->open || e->owner != f->depth) return (FormatOrder){0};
    unsigned id = formatting_id(e->tag);
    if (count < 16) names |= (uint64_t)id << (4 * count);
    for (unsigned width = 1; width <= 16 && width <= count; width++)
      if (((names >> (4 * (count % width))) & 15) != id)
        periods &= (uint16_t)~(1u << (width - 1));
    if (!periods) return (FormatOrder){0};
    count++;
  }
  for (unsigned width = 1; width < 16; width++)
    if (periods & (1u << (width - 1))) {
      names &= (UINT64_C(1) << (4 * width)) - 1;
      break;
    }
  return (FormatOrder){.names = names, .open = UINT32_MAX};
}

enum ChangeKey {
  CHANGE_LITERAL,
  CHANGE_NAME,
  CHANGE_FOLLOWING,
  CHANGE_CHOICES
};

static enum Tag read_format_tag(TSLexer *lexer) {
  char name[9];
  size_t n = 0;
  while (n < sizeof(name) && alpha(lexer->lookahead)) {
    name[n++] = (char)fold(lexer->lookahead);
    advance(lexer);
  }
  if (
    !n ||
    n == sizeof(name) ||
    (!tag_end(lexer->lookahead) && !lexer->eof(lexer))
  )
    return TAG_other;
  name[n] = 0;
  for (unsigned id = 1; id < FORMAT_IDS; id++)
    if (!strcmp(name, tags[formatting_tags[id]].name))
      return formatting_tags[id];
  for (
    size_t i = 0; i < sizeof(formatting_markers) / sizeof(*formatting_markers);
    i++
  )
    if (!strcmp(name, tags[formatting_markers[i]].name))
      return formatting_markers[i];
  return TAG_other;
}

static unsigned following_end_name(TSLexer *lexer) {
  spaces(lexer);
  if (lexer->lookahead != '>') return 0;
  advance(lexer);
  while (!lexer->eof(lexer) && lexer->lookahead != '<') advance(lexer);
  if (lexer->lookahead != '<') return 0;
  advance(lexer);
  if (lexer->lookahead != '/') return 0;
  advance(lexer);
  unsigned id = formatting_id(read_format_tag(lexer));
  spaces(lexer);
  return lexer->lookahead == '>' ? id : 0;
}

static unsigned following_end_pattern(TSLexer *lexer, unsigned id) {
  unsigned next = following_end_name(lexer);
  if (!next) return 0;
  unsigned third = following_end_name(lexer);
  return (next == id) |
    (unsigned)(third == id) << 1 |
    (unsigned)(next == third) << 2;
}

static unsigned displaced_end_token(const Scanner *s, unsigned id) {
  uint16_t bit = (uint16_t)(1u << id);
  if (!(s->reconstructed & bit)) return STRAY_END;
  if (((s->format_context >> 16) & bit) || younger_formats(s, id))
    return NESTED_ELEMENT;
  return RECONSTRUCTED_END;
}

static unsigned format_end_context(const Scanner *s, unsigned id) {
  if (!s->displaced[id]) return id;
  unsigned token = displaced_end_token(s, id);
  return (token == STRAY_END ? 16 : token == NESTED_ELEMENT ? 32 : 48) + id;
}

static unsigned bit_count(unsigned mask) {
  unsigned count = 0;
  for (; mask; mask &= mask - 1) count++;
  return count;
}

static unsigned choice_slots(unsigned width, unsigned features) {
  return width << bit_count(features);
}

static unsigned choice_table_bytes(const Scanner *s) {
  return (choice_slots(s->change_width, s->change_features) + 1) / 2;
}

static unsigned change_bytes(const Scanner *s) {
  switch (s->change_key) {
    case CHANGE_CHOICES:
      return choice_table_bytes(s) + (s->change_period + 7u) / 8;
    case CHANGE_NAME:
    case CHANGE_FOLLOWING:
      return 4u * s->change_period;
    default:
      return (s->change_period + 3u) / 4;
  }
}

static unsigned slot_mask(const uint8_t *table, unsigned slot) {
  return (table[slot / 2] >> (4 * (slot % 2))) & 15;
}

static uint64_t choice_contexts(uint64_t corrections) {
  uint64_t displaced =
    (corrections >> 16 | corrections >> 32 | corrections >> 48) & UINT16_MAX;
  return (corrections & UINT16_MAX) | (displaced * UINT64_C(0x100010001) << 16);
}

static unsigned choice_bits(unsigned mask) {
  unsigned rest = mask & (mask - 1);
  return !rest ? 0 : rest & (rest - 1) ? 2 : 1;
}

static unsigned choice_column(unsigned features, unsigned selected) {
  unsigned column = 0;
  for (unsigned bit = 1; selected; bit <<= 1) {
    if (features & (selected & -selected)) column |= bit;
    selected &= selected - 1;
  }
  return column;
}

static unsigned choice_code(unsigned mask, unsigned rank) {
  for (unsigned code = 0; code < 4; code++) {
    if (!(mask & (1u << code))) continue;
    if (!rank) return code;
    rank--;
  }
  return 1;
}

static unsigned format_code(unsigned token) {
  return token == STRAY_END ? 3u : token == NESTED_ELEMENT ? 2u : 1u;
}

static unsigned next_format_choice(
  Scanner *s,
  TSLexer *lexer,
  unsigned id,
  unsigned state,
  bool rebuilt,
  unsigned token
) {
  unsigned index = s->change_index;
  unsigned features = state | (rebuilt ? REBUILT_BIT : 0);
  if (s->change_features & FOLLOWING_BITS)
    features |= following_end_pattern(lexer, id) << FOLLOWING_SHIFT;
  unsigned slot = ((unsigned)s->change_phase << bit_count(s->change_features)) |
    choice_column(features, s->change_features);
  unsigned mask = slot_mask(s->change_pattern, slot);
  const uint8_t *ranks = s->change_pattern + choice_table_bytes(s);
  unsigned bits = choice_bits(mask), rank = 0, kept = 0;
  for (; kept < bits && index + kept < s->change_period; kept++)
    rank |= (unsigned)((ranks[(index + kept) / 8] >> ((index + kept) % 8)) & 1)
      << kept;
  unsigned code;
  if (!mask || !(s->change_contexts & (UINT64_C(1) << state))) code = 0;
  else if (kept == bits) code = choice_code(mask, rank);
  else {
    // A missing rank leaves several possible results. Code zero stands for
    // the ordinary scanner result and can agree with an explicit diagnosis.
    unsigned possible = 0;
    for (unsigned r = rank; r < bit_count(mask); r += 1u << kept) {
      unsigned c = choice_code(mask, r);
      possible |= 1u << (c ? c : format_code(token));
    }
    code = choice_bits(possible) ? 1 : choice_code(possible, 0);
  }
  if (lexer && lexer->log)
    lexer->log(
      lexer,
      "format_choice state:%u, slot:%u, mask:%u, rank:%u, code:%u, index:%u",
      state,
      slot,
      mask,
      rank,
      code,
      index
    );
  index += bits;
  if (s->change_cycle && index >= s->change_cycle) index = 0;
  else if (!s->change_cycle && index > s->change_period)
    index = s->change_period;
  s->change_index = (uint16_t)index;
  if (++s->change_phase == s->change_width) s->change_phase = 0;
  return code;
}

static unsigned
next_format_result(Scanner *s, TSLexer *lexer, enum Tag tag, unsigned token) {
  if (!s->change_left || s->planning) return token;
  bool rebuilt = s->change_rebuilt;
  s->change_rebuilt = false;
  if (s->change_skip) {
    s->change_skip--;
    return token;
  }
  if (s->change_order.names) {
    unsigned id = formatting_id(tag);
    token = ordered_end(&s->change_order, id, s->displaced);
    if (!--s->change_left) s->change_order = (FormatOrder){0};
    return token;
  }
  unsigned index = s->change_index, code;
  if (s->change_key == CHANGE_CHOICES) {
    unsigned id = formatting_id(tag);
    unsigned state = format_end_context(s, id);
    uint64_t context = UINT64_C(1) << state;
    if (!(choice_contexts(s->change_contexts) & context)) return token;
    code = next_format_choice(s, lexer, id, state, rebuilt, token);
  } else {
    if (s->change_key) {
      unsigned id = formatting_id(tag);
      index = 16 * index +
        (s->change_key == CHANGE_NAME ? id : following_end_pattern(lexer, id));
    }
    code = (s->change_pattern[index / 4] >> (2 * (index % 4))) & 3;
    if (++s->change_index == s->change_period) s->change_index = 0;
  }
  if (code)
    token = code == 3 ? STRAY_END
      : code == 2     ? NESTED_ELEMENT
                      : RECONSTRUCTED_END;
  if (!--s->change_left) {
    s->change_period = s->change_index = 0;
    s->change_key = CHANGE_LITERAL;
    s->change_cycle = s->change_features = 0;
    s->change_contexts = 0;
    s->change_phase = s->change_width = 0;
  }
  return token;
}

// Keep live formatting entries across sibling boundaries during lookahead.
static unsigned
forecast_end(Scanner *s, TSLexer *lexer, enum Tag tag, unsigned original) {
  FormatForecast *f = format_forecast(s);
  if (!f) {
    uint32_t left = s->change_left, skip = s->change_skip;
    unsigned result = next_format_result(s, lexer, tag, original);
    if (lexer->log && !s->planning)
      lexer->log(
        lexer,
        "format_end tag:%s, left:%u, skip:%u, ordinary:%u, result:%u",
        tags[tag].name,
        left,
        skip,
        original,
        result
      );
    if (
      s->open[tag] >= FORMAT_ENDED &&
      original == STRAY_END &&
      result != STRAY_END
    )
      s->open[tag] += 2;
    return result;
  }
  f->ambiguous |= f->stale;
  uint32_t ordinal = f->ordinal++;
  FormatEntry *e = forecast_entry(f, tag);
  if (!f->tried_order && f->depth > 1 && e && !e->written && e->open) {
    f->tried_order = true;
    f->order = f->initial_order = reconstructed_order(f);
    f->order_start = ordinal;
  }
  bool written = e && e->written;
  unsigned result = original;
  bool reconstructed_here = e && !e->written && e->open && e->owner == f->depth;
  if (!e || !e->written) {
    if (!e || !e->open) result = STRAY_END;
    else {
      result = e->owner < f->depth &&
          (original == NESTED_ELEMENT ||
            e->special_depth < s->end_depth[END_SPECIAL])
        ? NESTED_ELEMENT
        : RECONSTRUCTED_END;
      uint16_t closed = 0;
      for (FormatEntry *child = e + 1; child < f->entries + f->count; child++) {
        if (child->open && !child->written) {
          child->open = false;
          closed |= (uint16_t)(1u << formatting_id(child->tag));
          result = NESTED_ELEMENT;
        }
      }
      closed &= (uint16_t)~f->ambiguous;
      for (
        FormatEntry *prior = f->entries + f->floor; closed && prior < e; prior++
      )
        if (prior->open) {
          uint16_t bit = (uint16_t)(1u << formatting_id(prior->tag));
          f->ambiguous |= closed & bit;
          closed &= (uint16_t)~bit;
        }
    }
    if (e) forecast_remove(f, e);
  }
  if (
    (!reconstructed_here && !f->ambiguous) ||
    (!e && !(f->ambiguous & (1u << formatting_id(tag))))
  )
    result = original;
  if (
    written &&
    s->open[tag] >= FORMAT_ENDED &&
    e->normal_depth == s->end_depth[END_NORMAL] &&
    e->special_depth < s->end_depth[END_SPECIAL]
  ) {
    result = NESTED_ELEMENT;
    if (!f->shadow_depth || e->written < f->shadow_depth)
      f->shadow_depth = e->written;
    forecast_remove(f, e);
    e = NULL;
  }
  if (
    s->open[tag] >= FORMAT_ENDED && original == STRAY_END && result != STRAY_END
  )
    s->open[tag] += 2;
  bool reprocess = !e &&
    result != original &&
    f->depth == 1 &&
    s->open[tag] < FORMAT_ENDED &&
    open_in_scope(s, tag);
  if (reprocess) f->finished = true;
  unsigned code = format_code(result) - 1;
  bool nested = result != original && f->depth != 1;
  if (nested && !f->nested_change) {
    f->nested_change = true;
    f->first_change = ordinal;
  }
  if (f->nested_change) {
    if (f->change_count == f->change_capacity) {
      void *p = grow(f->changes, &f->change_capacity, sizeof(*f->changes));
      if (!p) {
        s->planning->failed = true;
        return original;
      }
      f->changes = p;
    }
    unsigned id = formatting_id(tag);
    f->changes[f->change_count++] = (FormatDecision){
      .features = (uint16_t)(format_end_context(s, id) |
        (following_end_pattern(lexer, id) << FOLLOWING_SHIFT) |
        (f->rebuilt ? REBUILT_BIT : 0)),
      .result = (uint8_t)(code + 1),
      .correction = (uint8_t)(nested ? code + 1 : 0)
    };
    if (nested) f->last_change = f->change_count;
  }
  f->rebuilt = false;
  if (f->order.names) {
    unsigned id = formatting_id(tag);
    if (ordered_end(&f->order, id, s->displaced) == result)
      f->order_end = ordinal + 1;
    else f->order.names = 0;
  }
  if (f->depth == 1) {
    if (f->end_count == f->end_capacity) {
      void *p = grow(f->ends, &f->end_capacity, sizeof(*f->ends));
      if (!p) {
        s->planning->failed = true;
        return original;
      }
      f->ends = p;
    }
    f->ends[f->end_count++] = reprocess ? 3 : (unsigned char)code;
    if (result != original) f->needed = f->end_count;
  }
  return result;
}

static bool clears_marker_on_pop(enum Tag tag) {
  return tag == TAG_caption ||
    tag == TAG_td ||
    tag == TAG_th ||
    tag == TAG_template;
}

// Lookalike tags only widen the bounds. Cache the scan through EOF for later sibling probes.
static bool scan_format_suffix(
  Scanner *s,
  TSLexer *lexer,
  enum Tag first,
  bool find_crossing
) {
  bool known = s->marker_ends != 0;
  uint16_t possible = s->marker_ends & ~1u;
  if (known && !possible) return false;
  bool marker = formatting_marker(first);
  bool clear = clears_marker_on_pop(first) ||
    s->open[TAG_caption] ||
    s->open[TAG_td] ||
    s->open[TAG_th] ||
    s->open[TAG_template];
  uint16_t seen = (uint16_t)(1u << formatting_id(first)), repeated = 0,
           ends = 0;
  uint16_t starts = clear ? seen & ~1u : 0;
  bool crossing = false;
  while (!lexer->eof(lexer)) {
    int32_t c = lexer->lookahead;
    advance(lexer);
    if (c != '<') continue;
    bool end = lexer->lookahead == '/';
    if (end) advance(lexer);
    enum Tag tag = read_format_tag(lexer);
    if (end ? formatting_marker(tag) : clears_marker_on_pop(tag)) clear = true;
    if (!end && formatting_marker(tag)) marker = true;
    unsigned id = formatting_id(tag);
    if (id) {
      uint16_t bit = (uint16_t)(1u << id);
      if (end) {
        if (repeated && (seen & bit)) crossing = true;
        ends |= bit;
      } else {
        if (clear) starts |= bit;
        repeated |= seen & bit;
        seen |= bit;
      }
    }
    if ((repeated & ends) || (marker && (seen & (ends | possible))))
      crossing = true;
    if (find_crossing && crossing && (known || !marker)) return true;
  }
  if (!known && marker) {
    // Bit zero records a scan even with no formatting end tags.
    s->marker_ends = ends | 1u;
    s->starts_after_clear = starts;
  }
  return crossing;
}

static bool load_format_hints(Scanner *s, TSLexer *lexer);

static bool reconstructing_start(enum Tag tag) {
  switch (tag) {
    case TAG_rb:
    case TAG_rp:
    case TAG_rt:
    case TAG_rtc:
    case TAG_dialog:
      return false;
    case TAG_applet:
    case TAG_area:
    case TAG_br:
    case TAG_button:
    case TAG_embed:
    case TAG_img:
    case TAG_input:
    case TAG_keygen:
    case TAG_marquee:
    case TAG_object:
    case TAG_select:
    case TAG_wbr:
    case TAG_xmp:
      return true;
    default:
      return !tags[tag].special;
  }
}

// Hash collisions can disable batching. Eviction compares normalized attributes and marker counts.
static bool
record_format_key(FormattingProbe *p, enum Tag tag, const Attributes *a) {
  if (p->key_count == p->key_capacity) {
    void *keys = grow(p->keys, &p->key_capacity, sizeof(*p->keys));
    if (!keys) return false;
    p->keys = keys;
  }
  p->keys[p->key_count++] = format_key(p->markers, tag, a);
  return true;
}

static int compare_keys(const void *left, const void *right) {
  uint64_t a = *(const uint64_t *)left, b = *(const uint64_t *)right;
  return (a > b) - (a < b);
}

static bool no_evictions(FormattingProbe *p) {
  if (p->key_count <= NOAHS_ARK) return true;
  qsort(p->keys, p->key_count, sizeof(*p->keys), compare_keys);
  for (size_t i = NOAHS_ARK; i < p->key_count; i++)
    if (p->keys[i] == p->keys[i - NOAHS_ARK]) return false;
  return true;
}

static void
probe_format_start(OwnerScan *plan, enum Tag tag, bool html, TSLexer *lexer) {
  FormattingProbe *p = plan->probe;
  p->depth++;
  if (html && tags[tag].special && !p->first_block) p->first_block = p->depth;
  if (html && formatting_id(tag)) p->written[formatting_id(tag)]++;
  if (html && formatting_marker(tag)) p->markers++;
  if (!html || !formatting_id(tag)) return;
  Attributes a = {0};
  if (!formatting_attributes(&a, lexer) || !record_format_key(p, tag, &a))
    plan->failed = true;
  if (!plan->failed && !p->markers && tag == p->tag) {
    if (p->count == p->capacity) {
      void *entries = grow(p->entries, &p->capacity, sizeof(*p->entries));
      if (entries) p->entries = entries;
      else plan->failed = true;
    }
    if (!plan->failed) {
      bool equal = same_attributes(&p->attributes, &a);
      p->entries[p->count++] = equal;
      p->equal += equal;
    }
  }
  ts_free(a.text);
  ts_free(a.names);
}

static void probe_format_end(OwnerScan *plan, enum Tag tag) {
  FormattingProbe *p = plan ? plan->probe : NULL;
  if (!p || p->markers || p->tag != tag) return;
  if (p->count) p->equal -= p->entries[--p->count];
  else p->consumed = true;
}

static void probe_adoption(Scanner *s, enum Tag tag, bool unfinished) {
  FormattingProbe *p = s->planning ? s->planning->probe : NULL;
  if (!p) return;
  p->adoption = true;
  if (
    !unfinished &&
    tag != p->tag &&
    !p->written[formatting_id(tag)] &&
    p->first_block > 4 &&
    s->open[tag] / 2 + ADOPTION_BLOCKS >= (uint64_t)p->special_depth + 2
  )
    p->removal_child = p->children + 1;
}

static unsigned saved_format_word(enum Tag tag, bool html) {
  if (html && formatting_marker(tag)) return 9;
  if (html && tag == TAG_form) return 3 + FORM_NAME_WORDS;
  return html && formatting_id(tag) ? 3 : 1;
}

static bool plan_format(Scanner *s, TSLexer *lexer);

static unsigned child_scope(const Scanner *s, enum Tag tag, bool custom) {
  unsigned scope = s->scope & ~(IMPLIED_MASK | CURRENT_RUBY);
  if (
    tags[tag].special && tag != TAG_address && tag != TAG_div && tag != TAG_p
  ) {
    if (
      tag == TAG_form &&
      (scope & (LIST_ITEM | DEFINITION)) &&
      (!(scope & FORM_HIDES_LIST) || s->detached_form)
    )
      scope |= FORM_HIDES_LIST;
    else scope &= ~(LIST_ITEM | DEFINITION | FORM_HIDES_LIST);
  }
  switch (tag) {
    case TAG_table:
      scope = (scope & FORMATTING_ANCHOR) | IN_TABLE | TABLE_BODY;
      break;
    case TAG_template:
    case TAG_html:
      scope = 0;
      break;
    case TAG_applet:
    case TAG_marquee:
    case TAG_object:
      scope &= ~(DEFAULT_SCOPE | FORMATTING_ANCHOR);
      break;
    case TAG_caption:
      scope &= ~(DEFAULT_SCOPE | FORMATTING_ANCHOR | TABLE_BODY | CELL);
      scope |= TABLE_BREAKOUT;
      break;
    case TAG_a:
      scope |= FORMATTING_ANCHOR;
      break;
    case TAG_select:
      scope &= ~DEFAULT_SCOPE;
      scope |= SELECT;
      break;
    case TAG_button:
      scope |= BUTTON;
      scope &= ~PARAGRAPH;
      break;
    case TAG_td:
    case TAG_th:
      scope &= ~(
        DEFAULT_SCOPE | FORMATTING_ANCHOR | LIST_ITEM | DEFINITION | TABLE_BODY
      );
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
      scope |= IN_RUBY | CURRENT_RUBY;
      break;
    case TAG_rtc:
      scope |= IMPLIED_RTC;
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
  if (!(scope & SELECT) || tag == TAG_select)
    scope &= ~(SELECT_OPTION | SELECT_OPTGROUP);
  else if (tag == TAG_option) scope |= SELECT_OPTION;
  else if (tag == TAG_optgroup) scope |= SELECT_OPTGROUP;
  if (s->form_pointer || (scope & (SELECT | IN_RUBY))) {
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
      default:
        break;
    }
  }
  return scope;
}
static bool closes_scoped(const Scanner *s, enum Tag next) {
  unsigned scope = s->scope;
  unsigned implied = current_is_copy(s) ? 0 : scope & IMPLIED_MASK;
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
  if ((scope & TABLE_BREAKOUT) && table_structure(next)) return true;
  if (next == TAG_a || next == TAG_nobr) {
    unsigned id = formatting_id(next);
    if (
      s->displaced[id] ? written_above_copy(s, id)
                       : open_in_scope(s, next) &&
          (next == TAG_nobr || (scope & FORMATTING_ANCHOR))
    )
      return true;
  }
  if (
    (next == TAG_button && (scope & BUTTON)) ||
    ((next == TAG_select || next == TAG_input) && (scope & SELECT))
  )
    return true;
  if (!(scope & FORM_HIDES_LIST) || s->detached_form) {
    if (next == TAG_li && (scope & LIST_ITEM)) return true;
    if ((next == TAG_dd || next == TAG_dt) && (scope & DEFINITION)) return true;
  }
  if (
    (scope & PARAGRAPH) &&
    (closes_p(s, next) ||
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
static bool fostered(const Scanner *s) {
  return (s->scope & TABLE_BREAKOUT) && !open_in_scope(s, TAG_caption);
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

static bool prevents_frameset(enum Tag tag, bool hidden) {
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
      return !hidden;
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

static unsigned misplaced_start_name(const Scanner *s, enum Tag tag) {
  switch (tag) {
    case TAG_option:
      return s->scope & SELECT_OPTION ? SELECT_NAME : 0;
    case TAG_optgroup:
    case TAG_hr:
      return s->scope & (SELECT_OPTION | SELECT_OPTGROUP) ? SELECT_NAME : 0;
    case TAG_rt:
    case TAG_rp:
      if ((s->scope & IMPLIED_MASK) == IMPLIED_RTC) return 0;
      // fall through
    case TAG_rb:
    case TAG_rtc:
      return s->scope & CURRENT_RUBY ? 0 : RUBY_NAME;
    default:
      return 0;
  }
}

static bool foreign_namesake(const Scanner *s, enum Tag tag) {
  return s->region &&
    (s->foreign[tag] == s->region ||
      (across_detached_form(s) &&
        (s->form_names[tag / 64] & (UINT64_C(1) << (tag % 64)))));
}

// Save the outer form on the grammar stack. Capture the foreign names and
// depth range visible at entry, before this form becomes an HTML boundary.
static void enter_form(Scanner *s, Label *label) {
  if (s->form_level) {
    uint32_t skipped = s->form_level - 1 - s->form_floor;
    label->form_words[0] = ((uint64_t)skipped << 32) | s->form_level;
    label->form_words[1] =
      ((uint64_t)s->foreign_floor << 32) | s->foreign_level;
    memcpy(label->form_words + 2, s->form_names, sizeof(s->form_names));
    for (unsigned i = 0; i < FORM_WORDS; i++)
      if (label->form_words[i]) label->form_word = (uint8_t)(i + 1);
  }
  uint64_t names[FORM_NAME_WORDS] = {0};
  if (s->region) {
    for (unsigned i = 0; i < TAG_other; i++)
      if (foreign_namesake(s, (enum Tag)i))
        names[i / 64] |= UINT64_C(1) << (i % 64);
  }
  memcpy(s->form_names, names, sizeof(names));
  uint32_t depth = s->end_depth[END_FOREIGN];
  if (!across_detached_form(s)) s->foreign_floor = s->region ? depth : 0;
  s->foreign_level = s->region ? depth + 1 : 0;
  depth = s->end_depth[END_SPECIAL];
  if (!s->detached_form || depth != s->form_level) s->form_floor = depth;
  s->form_level = depth + 1;
}

static bool begin_element(
  Scanner *s,
  TSLexer *lexer,
  const TagName *name,
  unsigned context,
  bool hidden
) {
  enum Tag tag = name->tag;
  if (s->hint_skip && s->hint_skip != UINT32_MAX) s->hint_skip++;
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
    context = !current_is_copy(s) &&
        (spelled(name, "mglyph") || spelled(name, "malignmark"))
      ? BEGIN_MATH
      : BEGIN_HTML;
  if (context == BEGIN_ANNOTATION)
    context = tag == TAG_svg ? BEGIN_SVG : BEGIN_MATH;
  if (
    (s->displaced_names || format_forecast(s)) &&
    context == BEGIN_HTML &&
    reconstructing_start(tag) &&
    !(hidden && (token == TABLE_ELEMENT || fostered(s)))
  ) {
    if (tag == TAG_a || tag == TAG_nobr) {
      unsigned id = formatting_id(tag);
      if (s->displaced[id]) close_displaced(s, id);
      FormatForecast *f = format_forecast(s);
      FormatEntry *e = f ? forecast_entry(f, tag) : NULL;
      if (e) forecast_remove(f, e);
    }
    reconstruct_formats(s);
  }
  if (context == BEGIN_HTML && table_structure(tag)) pop_copies(s);
  if (!s->frameset_disallowed && context == BEGIN_HTML)
    s->frameset_disallowed = prevents_frameset(tag, hidden);
  Label *label = &s->label;
  *label = (Label){
    .stage = PUSHING,
    .kind = (uint16_t)(token == BEGIN_HEAD && tag == TAG_noscript
        ? KIND_HEAD_NOSCRIPT
        : element_kind(name, context, lexer))
  };
  if (context == BEGIN_HTML && tag == TAG_form) {
    if (!s->open[TAG_template]) s->form_pointer = true;
    if (token == TABLE_ELEMENT || fostered(s)) label->kind = KIND_TABLE_FORM;
  }
  bool html = context == BEGIN_HTML && tag != TAG_svg && tag != TAG_math;
  if (html && tags[tag].kind == PLAIN && !lexer->eof(lexer))
    s->plaintext = true;
  if (
    html &&
    tag == TAG_image &&
    !s->frameset_root &&
    tag_matches(lexer, COMPLETE_TAG)
  )
    label->kind = KIND_IMAGE;
  unsigned scope = html
    ? child_scope(s, tag, custom_name(name))
    : P_REQUIRES_END | (s->scope & (TABLE_SCOPE | FORMATTING_ANCHOR));
  scope &= ~(FORMAT_MASK | FORMAT_BLOCK | FORMAT_INLINE);
  if (html) {
    unsigned format = formatting_id(tag);
    if (format) scope |= format << FORMAT_SHIFT;
    else {
      for (unsigned id = 1; id < FORMAT_IDS; id++)
        if (open_in_scope(s, formatting_tags[id])) {
          scope |= tags[tag].special
            ? FORMAT_BLOCK
            : FORMAT_INLINE | (ended_formats(s) << FORMAT_SHIFT);
          break;
        }
    }
  }
  s->start_name_issue = html ? (uint8_t)misplaced_start_name(s, tag) : 0;
  if (token == TABLE_ELEMENT) scope |= TABLE_BREAKOUT;
  label->save = scope ^ s->scope;
  enum ElementSpace space = html ? HTML_SPACE
    : label->kind == KIND_HTML_INTEGRATION ||
      label->kind == KIND_MATH_TEXT ||
      label->kind == KIND_ANNOTATION
    ? FOREIGN_SCOPE_BOUNDARY
    : FOREIGN_SPACE;
  uint64_t previous;
  if (tag == TAG_other) previous = s->owners.owner;
  else if (!html) previous = s->foreign[tag];
  else {
    // Measure from parent scope so repeated nesting has a constant frame size.
    uint64_t outer = s->open[tag];
    // An out-of-scope formatting anchor loses its stack entry when the new
    // anchor's name is fixed. Its written descendants still own their ranges.
    if (
      tag == TAG_a &&
      outer < FORMAT_ENDED &&
      (s->scope & FORMATTING_ANCHOR) &&
      !name->unfinished &&
      !open_in_scope(s, TAG_a)
    )
      outer = 0;
    previous = outer >= FORMAT_ENDED ? outer
      : outer ? 1 + (end_scope(s, tag, false) - outer) / 2
              : 0;
    if (tag == TAG_form) {
      enter_form(s, label);
      previous = previous * 2 + s->detached_form;
      s->detached_form = false;
    }
    if (tag == TAG_template) {
      previous = previous * TEMPLATE_MODE_COUNT + s->template_mode;
      s->template_mode = TEMPLATE_INITIAL;
    }
  }
  s->scope = scope;
  label->frame = tag |
    ((unsigned)space << TAG_BITS) |
    (enter_region(s, html, previous) << FRAME_BITS);
  // The document element has no parent scope to save. Its fixed frame is
  // restored at BOUNDARY_HTML, independently of the range of the CST node.
  if (html && tag == TAG_html) label->frame = 0;
  change_end_depth(s, tag, space, 1);
  if (format_forecast(s) && !forecast_open(s, tag, html, lexer)) {
    s->planning->failed = true;
    return false;
  }
  if (s->planning && s->planning->probe)
    probe_format_start(s->planning, tag, html, lexer);
  if (html && formatting_marker(tag)) {
    label->prepare_owner = !s->marker_ends && s->listed_formats;
    label->form_words[0] = s->reconstructed;
    for (unsigned i = 1; i < FORMAT_IDS; i++) {
      unsigned word = (i + 1) / 2;
      label->form_words[word] |= (uint64_t)s->displaced[i]
        << ((i % 2 ? 0 : 32));
      if (s->displaced[i]) label->form_word = (uint8_t)(word + 1);
      s->displaced[i] = 0;
    }
    if (s->displaced_names) {
      label->form_words[8] = s->format_order;
      label->form_word = 9;
    }
    s->format_order = 0;
    s->displaced_names = s->reconstructed = 0;
  } else if (s->reconstructed) {
    unsigned word = html && tag == TAG_form ? 2 + FORM_NAME_WORDS : 0;
    label->form_words[word] = s->reconstructed;
    label->form_word = (uint8_t)(word + 1);
  }
  if (html && formatting_id(tag)) {
    uint64_t saved = label->frame >> FRAME_BITS;
    unsigned id = formatting_id(tag);
    uint16_t bit = (uint16_t)(1u << id);
    label->frame = (label->frame & ((1u << FRAME_BITS) - 1)) |
      ((4 * saved + ((s->listed_formats & bit) ? 2 : 0)) << FRAME_BITS);
    s->listed_formats |= bit;
    if (s->unchecked_formats) s->unchecked_formats--;
    else label->prepare_owner = !s->planning || !s->planning->probe;
    if (s->displaced_names) {
      label->form_words[0] |= (uint64_t)s->displaced_names << 16;
      label->form_word = 1;
    }
    if (s->displaced[id]) {
      label->form_words[0] |= (uint64_t)s->displaced[id] << 32;
      label->form_word = 1;
      label->form_words[2] = older_formats(s, id);
      if (label->form_words[2]) label->form_word = 3;
      s->displaced[id] = 0;
      s->displaced_names &= (uint16_t)~bit;
      s->reconstructed &= (uint16_t)~bit;
    }
  }
  if (s->format_context) {
    unsigned word = format_context_word(tag, html);
    label->form_words[word] |= s->format_context << 16;
    if (label->form_word <= word) label->form_word = (uint8_t)(word + 1);
  }
  uint64_t active = s->reconstructed;
  s->format_context &= format_lanes(s->reconstructed);
  if (html && tags[tag].special)
    s->format_context = (s->format_context & ~active) | active << 16;
  else s->format_context |= active;
  if (end_barriers(tag, space) & (1u << END_NORMAL))
    s->format_context |= active << 32;
  if (s->listed_formats && (end_barriers(tag, space) & (1u << END_NORMAL))) {
    unsigned word = saved_format_word(tag, html);
    label->form_words[word] = s->listed_formats;
    if (label->form_word <= word) label->form_word = (uint8_t)(word + 1);
    s->listed_formats = 0;
  }
  if (s->removal_child) {
    unsigned word = saved_format_word(tag, html);
    label->form_words[word] |= (uint64_t)s->removal_child << 16;
    if (label->form_word <= word) label->form_word = (uint8_t)(word + 1);
    s->removal_child = 0;
  }
  uint64_t stamp = end_scope(s, tag, !html);
  if (tag == TAG_other) {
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
    .frame = boundary == BOUNDARY_HTML ? TAG_html : 0,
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
      enum Tag tag = (enum Tag)(label->frame & 255);
      if (formatting_marker(tag)) scan_format_suffix(s, lexer, tag, false);
      else if (!(tag == TAG_other ? next_owner(s, lexer)
                                  : plan_format(s, lexer)))
        return false;
      label->prepare_owner = false;
    }
    if (label->save) {
      unsigned bit = 0;
      while (!(label->save & (1u << bit))) bit++;
      unsigned digit = label->scope_digit ? bit / 4 : bit % 4;
      if (!valid[SAVE_0 + digit]) return false;
      if (label->scope_digit) label->save ^= 1u << bit;
      label->scope_digit = (uint8_t)!label->scope_digit;
      return emit(lexer, SAVE_0 + digit);
    }
    if (label->form_word) {
      uint64_t *word = &label->form_words[label->form_word - 1];
      if (*word) {
        unsigned token = PUSH_0 + (*word & 3);
        if (!valid[token]) return false;
        *word /= 4;
        return emit(lexer, token);
      }
      if (!valid[PUSH_FORM_SCOPE]) return false;
      label->form_word--;
      return emit(lexer, PUSH_FORM_SCOPE);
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
  if (valid[POP_FORM_SCOPE]) {
    if (label->form_word == FORM_WORDS) return false;
    label->form_word++;
    return emit(lexer, POP_FORM_SCOPE);
  }
  for (unsigned digit = 0; digit < 4; digit++) {
    if (!valid[POP_0 + digit]) continue;
    uint64_t *value = label->form_word
      ? &label->form_words[label->form_word - 1]
      : &label->frame;
    *value = *value * 4 + digit;
    return emit(lexer, POP_0 + digit);
  }
  for (unsigned digit = 0; digit <= RESTORE_6 - RESTORE_0; digit++) {
    if (!valid[RESTORE_0 + digit]) continue;
    if (label->scope_digit) {
      unsigned bit = 4u * (label->scope_digit - 1u) + digit;
      s->scope ^= 1u << bit;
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
  if (
    label->following_start &&
    closes_scoped(s, (enum Tag)(label->following_start - 1))
  )
    finish = FINISHED;
  if (!valid[finish]) return false;
  if (finish == MATCHED_END || finish == MISMATCHED_HEADING_END) {
    s->html_end = 0;
    if (opened == TAG_form && space == HTML_SPACE && !s->open[TAG_template])
      s->form_pointer = false;
  }
  if (s->hint_skip && s->hint_skip != UINT32_MAX) s->hint_skip--;
  uint64_t saved = label->frame >> FRAME_BITS;
  unsigned format = space == HTML_SPACE ? formatting_id((enum Tag)opened) : 0;
  bool evicted = format && (saved & 1);
  bool removed = space == HTML_SPACE &&
    opened == TAG_form &&
    (s->detached_form || (finish == MATCHED_END && !s->open[TAG_template]));
  if (format) {
    uint16_t bit = (uint16_t)(1u << format);
    if (saved & 2) s->listed_formats |= bit;
    else s->listed_formats &= (uint16_t)~bit;
    saved /= 4;
    if (format == s->prefix_format) s->prefix_format = 0;
  }
  bool clear_marker = space == HTML_SPACE &&
    formatting_marker((enum Tag)opened) &&
    (finish == MATCHED_END || clears_marker_on_pop((enum Tag)opened));
  if (s->planning && s->planning->probe) {
    FormattingProbe *probe = s->planning->probe;
    if (format && finish == MATCHED_END)
      probe_format_end(s->planning, (enum Tag)opened);
    if (clear_marker && probe->markers) probe->markers--;
    if (format && probe->depth > 1) probe->written[format]--;
    if (probe->first_block == probe->depth) probe->first_block = 0;
    if (--probe->depth == 1) probe->children++;
  }
  if (format_forecast(s)) {
    forecast_pop(format_forecast(s), finish, removed, clear_marker);
    if (!format_forecast(s)->depth) return emit(lexer, finish);
  }
  uint64_t previous = leave_region(s, saved);
  if (end_barriers((enum Tag)opened, space) & (1u << END_NORMAL)) {
    unsigned word = saved_format_word((enum Tag)opened, space == HTML_SPACE);
    s->listed_formats = (uint16_t)label->form_words[word];
  }
  if (space == HTML_SPACE && tags[opened].special && s->listed_formats) {
    uint64_t level = end_scope(s, TAG_b, false);
    for (unsigned id = 1; id < FORMAT_IDS; id++) {
      enum Tag name = formatting_tags[id];
      if (adopted_at_level(s, id, level)) {
        set_open(s, name, true, FORMAT_ENDED);
        if (!s->displaced[id]) insert_displaced(s, id, s->displaced_names);
        s->displaced[id]++;
        s->displaced_names |= (uint16_t)(1u << id);
        s->reconstructed &= (uint16_t)~(1u << id);
      }
    }
  }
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
    s->reconstructed &= (uint16_t)label->form_words[0];
    if (finish == MATCHED_END) s->owners.closing++;
    if (!--s->arbitrary_depth) s->owners = (Owners){0};
  } else {
    bool html = space == HTML_SPACE;
    enum Tag tag = (enum Tag)opened;
    if (html && tag == TAG_form) {
      s->foreign_level = (uint32_t)label->form_words[1];
      s->foreign_floor = (uint32_t)(label->form_words[1] >> 32);
      memcpy(s->form_names, label->form_words + 2, sizeof(s->form_names));
      s->form_level = (uint32_t)label->form_words[0];
      s->form_floor = s->form_level
        ? s->form_level - 1 - (uint32_t)(label->form_words[0] >> 32)
        : 0;
      s->detached_form = (previous & 1) != 0;
      previous /= 2;
    }
    if (html && tag == TAG_template) {
      s->template_mode = (uint8_t)(previous % TEMPLATE_MODE_COUNT);
      previous /= TEMPLATE_MODE_COUNT;
    }
    if (html && formatting_marker(tag)) {
      s->displaced_names = 0;
      s->reconstructed = (uint16_t)label->form_words[0];
      s->format_order = label->form_words[8];
      for (unsigned i = 1; i < FORMAT_IDS; i++) {
        s->displaced[i] =
          (uint32_t)(label->form_words[(i + 1) / 2] >> (i % 2 ? 0 : 32));
        if (s->displaced[i]) s->displaced_names |= (uint16_t)(1u << i);
      }
    } else if (!removed) {
      unsigned word = html && tag == TAG_form ? 2 + FORM_NAME_WORDS : 0;
      s->reconstructed &= (uint16_t)label->form_words[word];
    }
    if (format) {
      uint16_t bit = (uint16_t)(1u << format);
      uint32_t shadow = (uint32_t)(label->form_words[0] >> 32);
      uint64_t consumed =
        s->open[tag] >= FORMAT_ENDED ? (s->open[tag] - FORMAT_ENDED) / 2 : 0;
      if (consumed > shadow) {
        consumed -= shadow;
        shadow = 0;
        if (previous)
          previous = previous >= FORMAT_ENDED
            ? previous + 2 * consumed
            : FORMAT_ENDED + 2 * (consumed - 1);
      } else shadow -= (uint32_t)consumed;
      bool newly_displaced = finish == MISSING_END &&
        !evicted &&
        s->open[tag] &&
        s->open[tag] < FORMAT_ENDED;
      if ((newly_displaced || shadow) && !s->displaced[format])
        insert_displaced(
          s,
          format,
          (uint16_t)(newly_displaced ? label->form_words[0] >> 16
                                     : label->form_words[2])
        );
      if (shadow) {
        s->displaced[format] += shadow;
        s->displaced_names |= bit;
        s->reconstructed |= (uint16_t)label->form_words[0] & bit;
      }
      if (newly_displaced) {
        s->displaced[format]++;
        s->displaced_names |= bit;
        s->reconstructed &= (uint16_t)~bit;
      }
    }
    if (html && previous && previous < FORMAT_ENDED)
      previous = end_scope(s, tag, false) - 2 * (previous - 1);
    set_open(s, tag, html, previous);
  }
  unsigned saved_word =
    saved_format_word((enum Tag)opened, space == HTML_SPACE);
  s->removal_child = (uint32_t)(label->form_words[saved_word] >> 16);
  if (s->removal_child) {
    s->unchecked_formats = 0;
    if (!--s->removal_child) s->removal_child = UINT32_MAX;
  }
  unsigned word = format_context_word((enum Tag)opened, space == HTML_SPACE);
  s->format_context =
    (label->form_words[word] >> 16) & format_lanes(s->reconstructed);
  *label = (Label){0};
  return emit(lexer, finish);
}

static bool bad_attr(int32_t c) {
  return is_quote(c) || c == '<';
}
static bool bad_bare(int32_t c) {
  return bad_attr(c) || c == '=' || c == '`';
}
static bool text_character(TSLexer *lexer, unsigned token) {
  int32_t c = lexer->lookahead;
  if (lexer->eof(lexer) || bad_input(lexer)) return false;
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

static bool text_run(Scanner *s, TSLexer *lexer, unsigned token) {

  do {
    if (token == DATA_TEXT && !space(lexer->lookahead))
      s->frameset_disallowed = true;
    advance(lexer);
  } while (text_character(lexer, token));
  lexer->mark_end(lexer);
  return emit(lexer, token);
}

static bool
scan_name(Scanner *s, TSLexer *lexer, unsigned token, bool duplicate) {
  bool tag = token != ATTR_FULL_NAME;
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
    s->name_active = tag ? NAME_TAG : NAME_ATTRIBUTE;
    s->name_remaining = n;
    return emit(lexer, tag ? TAG_PARTS : ATTR_PARTS);
  }
  lexer->mark_end(lexer);
  if (lexer->eof(lexer)) {
    if (token == SELECT_NAME) token = SELECT_NAME_EOF;
    else if (token == RUBY_NAME) token = RUBY_NAME_EOF;
    else if (token == HEADING_NAME) token = HEADING_NAME_EOF;
  }
  return emit(lexer, token);
}

static unsigned name_part(TSLexer *lexer, unsigned mode) {
  unsigned token = source_problem(lexer);
  if (token) return token;
  if (mode == NAME_FRAGMENT) return FRAGMENT_TEXT;
  if (mode == NAME_TAG) return TAG_NAME_TEXT;
  if (lexer->lookahead == '=') return ATTR_EQUALS;
  return bad_attr(lexer->lookahead) ? ATTR_INVALID : ATTR_NAME_TEXT;
}
static bool name_parts(Scanner *s, TSLexer *lexer, const bool *valid) {
  unsigned mode = s->name_active;
  if (mode == NAME_FRAGMENT_START) {
    if (!valid[FRAGMENT_BEGIN]) return false;
    s->name_active = NAME_FRAGMENT;
    return emit(lexer, FRAGMENT_BEGIN);
  }
  if (!s->name_remaining) {
    unsigned end = mode == NAME_FRAGMENT ? FRAGMENT_END
      : mode == NAME_TAG                 ? TAG_NAME_END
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
  while (name ? !word_end(lexer) : !tag_close(lexer)) {
    parts |= bad_input(lexer);
    advance(lexer);
    length++;
  }
  if (parts) {
    s->name_active = NAME_FRAGMENT_START;
    s->name_remaining = length;
  } else lexer->mark_end(lexer);
  return emit(lexer, token);
}

static bool scan_doctype_word(Scanner *s, TSLexer *lexer, bool name) {
  unsigned token = name             ? DOCTYPE_NAME
    : fold(lexer->lookahead) == 'p' ? PUBLIC_KEYWORD
                                    : SYSTEM_KEYWORD;
  const char *expected = name ? "html"
    : token == PUBLIC_KEYWORD ? "public"
                              : "system";
  unsigned length = take_prefix(lexer, expected, true);
  if (!expected[length] && (!name || word_end(lexer))) {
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

static const char quirks_public_prefixes[][96] = {
  "+//silmaril//dtd html pro v0r11 19970101//",
  "-//as//dtd html 3.0 aswedit + extensions//",
  "-//advasoft ltd//dtd html 3.0 aswedit + extensions//",
  "-//ietf//dtd html 2.0 level 1//",
  "-//ietf//dtd html 2.0 level 2//",
  "-//ietf//dtd html 2.0 strict level 1//",
  "-//ietf//dtd html 2.0 strict level 2//",
  "-//ietf//dtd html 2.0 strict//",
  "-//ietf//dtd html 2.0//",
  "-//ietf//dtd html 2.1e//",
  "-//ietf//dtd html 3.0//",
  "-//ietf//dtd html 3.2 final//",
  "-//ietf//dtd html 3.2//",
  "-//ietf//dtd html 3//",
  "-//ietf//dtd html level 0//",
  "-//ietf//dtd html level 1//",
  "-//ietf//dtd html level 2//",
  "-//ietf//dtd html level 3//",
  "-//ietf//dtd html strict level 0//",
  "-//ietf//dtd html strict level 1//",
  "-//ietf//dtd html strict level 2//",
  "-//ietf//dtd html strict level 3//",
  "-//ietf//dtd html strict//",
  "-//ietf//dtd html//",
  "-//metrius//dtd metrius presentational//",
  "-//microsoft//dtd internet explorer 2.0 html strict//",
  "-//microsoft//dtd internet explorer 2.0 html//",
  "-//microsoft//dtd internet explorer 2.0 tables//",
  "-//microsoft//dtd internet explorer 3.0 html strict//",
  "-//microsoft//dtd internet explorer 3.0 html//",
  "-//microsoft//dtd internet explorer 3.0 tables//",
  "-//netscape comm. corp.//dtd html//",
  "-//netscape comm. corp.//dtd strict html//",
  "-//o'reilly and associates//dtd html 2.0//",
  "-//o'reilly and associates//dtd html extended 1.0//",
  "-//o'reilly and associates//dtd html extended relaxed 1.0//",
  "-//sq//dtd html 2.0 hotmetal + extensions//",
  "-//softquad software//dtd hotmetal pro 6.0::19990601::extensions to html 4.0//",
  "-//softquad//dtd hotmetal pro 4.0::19971010::extensions to html 4.0//",
  "-//spyglass//dtd html 2.0 extended//",
  "-//sun microsystems corp.//dtd hotjava html//",
  "-//sun microsystems corp.//dtd hotjava strict html//",
  "-//w3c//dtd html 3 1995-03-24//",
  "-//w3c//dtd html 3.2 draft//",
  "-//w3c//dtd html 3.2 final//",
  "-//w3c//dtd html 3.2//",
  "-//w3c//dtd html 3.2s draft//",
  "-//w3c//dtd html 4.0 frameset//",
  "-//w3c//dtd html 4.0 transitional//",
  "-//w3c//dtd html experimental 19960712//",
  "-//w3c//dtd html experimental 970421//",
  "-//w3c//dtd w3 html//",
  "-//w3o//dtd w3 html 3.0//",
  "-//webtechs//dtd mozilla html 2.0//",
  "-//webtechs//dtd mozilla html//",
};

typedef char ModeIdentifier[sizeof(quirks_public_prefixes[0]) + 1];

static bool read_mode_identifier(TSLexer *lexer, ModeIdentifier value) {
  if (!is_quote(lexer->lookahead)) return false;
  int32_t quote = lexer->lookahead;
  advance(lexer);
  size_t n = 0;
  while (!tag_close(lexer) && lexer->lookahead != quote) {
    int32_t c = lexer->lookahead;
    if (n < sizeof(ModeIdentifier) - 1)
      value[n++] = (char)(c > 0 && c < 128 ? fold(c) : 1);
    advance(lexer);
  }
  value[n] = 0;
  if (lexer->lookahead != quote) return false;
  advance(lexer);
  spaces(lexer);
  return true;
}

static bool starts_with(const char *value, const char *prefix) {
  return strncmp(value, prefix, strlen(prefix)) == 0;
}

static bool doctype_non_quirks(TSLexer *lexer) {
  spaces(lexer);
  if (!take(lexer, "html", true) || !word_end(lexer)) return false;
  spaces(lexer);
  if (lexer->lookahead == '>') return true;

  ModeIdentifier id;
  bool needs_system = false;
  if (fold(lexer->lookahead) == 'p') {
    if (!take(lexer, "public", true)) return false;
    spaces(lexer);
    if (!read_mode_identifier(lexer, id)) return false;
    if (
      !strcmp(id, "html") ||
      !strcmp(id, "-//w3o//dtd w3 html strict 3.0//en//") ||
      !strcmp(id, "-/w3c/dtd html 4.0 transitional/en")
    )
      return false;
    for (
      size_t i = 0;
      i < sizeof(quirks_public_prefixes) / sizeof(*quirks_public_prefixes);
      i++
    )
      if (starts_with(id, quirks_public_prefixes[i])) return false;
    needs_system = starts_with(id, "-//w3c//dtd html 4.01 frameset//") ||
      starts_with(id, "-//w3c//dtd html 4.01 transitional//");
    if (lexer->lookahead == '>') return !needs_system;
  } else {
    if (!take(lexer, "system", true)) return false;
    spaces(lexer);
  }
  return read_mode_identifier(lexer, id) &&
    !lexer->eof(lexer) &&
    (!needs_system || id[0]) &&
    strcmp(id, "http://www.ibm.com/data/dtd/v11/ibmxhtml1-transitional.dtd") !=
    0;
}

static bool markup_open(Scanner *s, TSLexer *lexer, const bool *valid) {
  if (lexer->lookahead == '!') {
    advance(lexer);
    lexer->mark_end(lexer);
    bool completable = true;
    if (lexer->lookahead == '-') {
      if (take(lexer, "--", false)) return false;
    } else if (fold(lexer->lookahead) == 'd') {
      if (take(lexer, "doctype", true)) {
        if (!valid[INITIAL_DOCTYPE_OPEN]) return false;
        lexer->mark_end(lexer);
        s->non_quirks = doctype_non_quirks(lexer);
        return emit(lexer, INITIAL_DOCTYPE_OPEN);
      }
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
  if (!alpha(lexer->lookahead) && lexer->lookahead != '_') {
    if (lexer->lookahead == '>') return emit(lexer, BOGUS_PI);
    unsigned token =
      decode_error(lexer->lookahead) ? DECODE_ERROR : FIRST_BAD_PI;
    unsigned width = 1;
    if (lexer->lookahead == '\r') {
      advance(lexer);
      width += lexer->lookahead == '\n';
    }
    return segment(s, lexer, BOGUS_PI, 0, 0, token, width);
  }
  while (
    alnum_ascii(lexer->lookahead) ||
    lexer->lookahead == '-' ||
    lexer->lookahead == '_'
  ) {
    if (length < sizeof(prefix) - 1)
      prefix[length] = (char)fold(lexer->lookahead);
    length++;
    advance(lexer);
  }
  if (lexer->eof(lexer)) return false;
  if (
    space(lexer->lookahead) ||
    lexer->lookahead == '?' ||
    lexer->lookahead == '>'
  ) {
    if (strcmp(prefix, "xml") && strcmp(prefix, "xml-stylesheet")) return false;
    return segment(s, lexer, BOGUS_PI, RESERVED_PI, length, 0, 0);
  }
  unsigned token = decode_error(lexer->lookahead) ? DECODE_ERROR : BAD_PI;
  return segment(s, lexer, BOGUS_PI, BOGUS_PI_TARGET, length, token, 1);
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
    if (
      bad_input(lexer) || (tags[tag].kind == RCDATA && lexer->lookahead == '&')
    )
      return consumed && emit(lexer, symbol);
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
  if (valid[SCRIPT_EOF] && s->script != DATA) {
    s->script = DATA;
    return emit(lexer, SCRIPT_EOF);
  }
  return valid[BOUNDARY] &&
    begin_end(
      s,
      lexer,
      BOUNDARY,
      s->plaintext ? MISSING_END : UNFINISHED_ELEMENT,
      NULL
    );
}

static bool
implied_element(Scanner *s, TSLexer *lexer, enum Tag tag, unsigned token) {
  begin_element(s, lexer, &(TagName){.tag = tag}, BEGIN_HTML, false);
  if (tag == TAG_body) s->frameset_disallowed = false;
  s->label.kind = (uint16_t)(IMPLIED_KIND_HTML + token - IMPLY_HTML);
  return emit(lexer, token);
}

static bool head_end(enum Tag tag) {
  return tag == TAG_head || tag == TAG_html || tag == TAG_body || tag == TAG_br;
}

static bool begin_document_section(
  Scanner *s,
  TSLexer *lexer,
  enum Tag tag,
  unsigned token
) {
  if (tag == TAG_frameset) {
    s->frameset_root = true;
    s->tail_allows_html = !s->open[TAG_html];
    s->body_ended = false;
  } else if (tag == TAG_body) s->frameset_disallowed = true;
  begin_element(s, lexer, &(TagName){.tag = tag}, BEGIN_HTML, false);
  return emit(lexer, token);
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
    return begin_element(
      s,
      lexer,
      &(TagName){.tag = tag},
      AFTER_HEAD_ELEMENT,
      false
    );
  }
  const enum Tag sections[] = {TAG_html, TAG_head, TAG_body};
  for (unsigned i = 0; i < sizeof(sections) / sizeof(*sections); i++) {
    bool frameset = sections[i] == TAG_body && tag == TAG_frameset;
    if (
      valid[EXPLICIT_BEGIN_HTML + i] &&
      !closing &&
      (tag == sections[i] || frameset)
    )
      return begin_document_section(s, lexer, tag, EXPLICIT_BEGIN_HTML + i);
    if (valid[IMPLY_HTML + i])
      return implied_element(s, lexer, sections[i], IMPLY_HTML + i);
  }
  return false;
}

static bool
text_boundary(Scanner *s, TSLexer *lexer, const bool *valid, bool unfinished) {
  if (valid[HEAD_NOSCRIPT_BOUNDARY])
    return begin_end(
      s,
      lexer,
      HEAD_NOSCRIPT_BOUNDARY,
      unfinished ? UNFINISHED_ELEMENT : MISSING_END,
      NULL
    );
  unsigned token = valid[BOUNDARY_HEAD] ? BOUNDARY_HEAD : BOUNDARY_COLGROUP;
  return valid[token] && begin_end(s, lexer, token, FINISHED, NULL);
}

static bool table_child(const Scanner *s, enum Tag tag, const bool *valid) {
  bool template_parent = valid[BEGIN_TEMPLATE];
  if (template_parent && !template_table_rules(s)) return true;
  if (tag == TAG_style || tag == TAG_script || tag == TAG_template) return true;
  if (template_parent ? s->template_mode == TEMPLATE_TABLE : valid[IMPLY_TBODY])
    return tag == TAG_caption ||
      tag == TAG_colgroup ||
      tag == TAG_thead ||
      tag == TAG_tbody ||
      tag == TAG_tfoot;
  if (template_parent ? s->template_mode == TEMPLATE_GROUP : valid[IMPLY_TR])
    return tag == TAG_tr;
  return tag == TAG_td || tag == TAG_th;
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
  if (table_structure(tag)) {
    if (
      (s->scope & (IN_TABLE | GROUP | ROW | CELL)) ||
      open_in_scope(s, TAG_caption)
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
  }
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
        !open_in_scope(s, TAG_caption);
    case TAG_select:
      return s->ignore_select && !(s->scope & SELECT);
    default:
      return false;
  }
}

static bool body_in_scope(const Scanner *s) {
  if (!s->body_ended) return open_in_scope(s, TAG_body);
  return s->end_depth[tags[TAG_body].end_scope] == (s->open[TAG_html] != 0);
}

static bool html_end_in_scope(const Scanner *s, enum Tag tag) {
  if (heading(tag)) {
    for (enum Tag h = TAG_h1; h <= TAG_h6; h++)
      if (open_in_scope(s, h)) return true;
    return false;
  }
  if (tag == TAG_body || (tag == TAG_html && s->body_ended))
    return body_in_scope(s);
  return open_in_scope(s, tag);
}

static bool closes_table_part(const Scanner *s) {
  return !(s->scope & CELL) &&
    (open_in_scope(s, TAG_tr) ||
      open_in_scope(s, TAG_tbody) ||
      open_in_scope(s, TAG_thead) ||
      open_in_scope(s, TAG_tfoot) ||
      open_in_scope(s, TAG_caption));
}

static bool known_end_matches(const Scanner *s, enum Tag tag) {
  return foreign_namesake(s, tag) ||
    (html_end_in_scope(s, tag) &&
      (tag != TAG_form || s->form_pointer || s->open[TAG_template]));
}

static bool end_can_match(
  Scanner *s,
  const TagName *name,
  const bool *valid,
  bool section
) {
  if (section || valid[BOUNDARY_HEAD])
    return extends_name(name, TAG_html) ||
      extends_name(name, TAG_body) ||
      (!valid[IMPLY_BODY] && extends_name(name, TAG_head));
  if (valid[HEAD_NOSCRIPT_BOUNDARY]) return extends_name(name, TAG_noscript);
  if (valid[FRAMESET_TEXT]) return extends_name(name, TAG_frameset);
  if (arbitrary_end_prefix(s, name)) return true;
  for (enum Tag tag = 0; tag < TAG_other; tag++)
    if (extends_name(name, tag)) {
      unsigned id = formatting_id(tag);
      if (id && !s->region && s->displaced[id]) {
        if (
          (s->reconstructed & (1u << id)) &&
          !((s->format_context >> 32) & (1u << id))
        )
          return true;
      } else if (known_end_matches(s, tag)) return true;
    }
  return false;
}

static bool
stray_end(Scanner *s, const TagName *name, bool can_close, const bool *valid) {
  enum Tag tag = name->tag;
  if (valid[BOUNDARY_HEAD]) return !head_end(tag);
  if (valid[HEAD_NOSCRIPT_BOUNDARY])
    return tag != TAG_noscript && tag != TAG_br;
  if (valid[BOUNDARY_COLGROUP])
    return tag == TAG_col || (tag == TAG_template && !s->open[TAG_template]);
  if (valid[FRAMESET_TEXT]) return tag != TAG_frameset;
  if (tag == TAG_other)
    return !can_close || !s->arbitrary_depth || !closes_arbitrary(s, name);
  bool matches = known_end_matches(s, tag);
  if (!matches && tag == TAG_form && !s->open[TAG_template])
    s->form_pointer = false;
  return !can_close || !(matches || (tag == TAG_table && closes_table_part(s)));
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

static bool misnested_document_end(const Scanner *s) {
  if (s->arbitrary_depth || s->region) return true;
  for (enum Tag i = 0; i < TAG_other; i++) {
    if (!s->open[i] || s->open[i] >= FORMAT_ENDED) continue;
    switch (i) {
      case TAG_dd:
      case TAG_dt:
      case TAG_li:
      case TAG_optgroup:
      case TAG_option:
      case TAG_p:
      case TAG_rb:
      case TAG_rp:
      case TAG_rt:
      case TAG_rtc:
      case TAG_tbody:
      case TAG_td:
      case TAG_tfoot:
      case TAG_th:
      case TAG_thead:
      case TAG_tr:
      case TAG_body:
      case TAG_html:
        break;
      case TAG_form:
        if (!s->detached_form) return true;
        break;
      default:
        return true;
    }
  }
  return false;
}

typedef struct {
  unsigned boundary, fallback;
  bool can_close, implied, omit_at_parent_end;
} CurrentEnd;

static CurrentEnd current_end(
  const Scanner *s,
  TSLexer *lexer,
  const bool *valid,
  const TagName *name,
  bool closing,
  bool eof,
  bool unwinding
) {
  enum Tag tag = name->tag;
  bool opening = !closing && !eof;
  CurrentEnd current = {
    .boundary = valid[FORM_BOUNDARY] ? FORM_BOUNDARY : BOUNDARY,
    .fallback = eof && !s->plaintext ? UNFINISHED_ELEMENT : MISSING_END,
    .can_close = valid[FORM_BOUNDARY] ||
      valid[BOUNDARY] ||
      valid[FOREIGN_BOUNDARY] ||
      valid[HEAD_NOSCRIPT_BOUNDARY] ||
      valid[HEADING_BOUNDARY]
  };
  if (valid[ANCHOR_BOUNDARY]) {
    current.boundary = ANCHOR_BOUNDARY;
    current.can_close = true;
  }
  if (valid[HEADING_BOUNDARY]) {
    current.boundary = HEADING_BOUNDARY;
    current.implied = opening && heading(tag) && !current_is_copy(s);
    if (closing && heading(tag)) current.fallback = MISMATCHED_HEADING_END;
  }
  if (valid[HEAD_NOSCRIPT_BOUNDARY]) {
    current.boundary = HEAD_NOSCRIPT_BOUNDARY;
    if (opening)
      current.implied = tag != TAG_link &&
        tag != TAG_meta &&
        tag != TAG_style &&
        tag != TAG_noframes &&
        tag != TAG_basefont &&
        tag != TAG_bgsound;
  }
  if (valid[FOREIGN_BOUNDARY]) {
    current.boundary = FOREIGN_BOUNDARY;
    current.implied = opening && (unwinding || foreign_breakout(name, lexer));
  }
  for (unsigned i = 0; i < TAG_COUNT; i++) {
    unsigned symbol = tags[i].boundary;
    if (!symbol || !valid[symbol]) continue;
    current.can_close = true;
    current.boundary = symbol;
    bool may_omit = omitted_before(s, (enum Tag)i, tag, closing, eof);
    if (i == TAG_p && (closing || eof) && (s->scope & P_REQUIRES_END))
      may_omit = false;
    if (i == TAG_head && opening && !metadata(tag)) may_omit = true;
    if (may_omit) current.fallback = FINISHED;
    else if (opening)
      current.omit_at_parent_end =
        omitted_before(s, (enum Tag)i, TAG_other, false, true) &&
        (i != TAG_p || !(s->scope & P_REQUIRES_END));
    if (i == TAG_rt || i == TAG_rp || i == TAG_optgroup || i == TAG_option)
      current.implied = i == TAG_option &&
        (tag == TAG_option || tag == TAG_optgroup) &&
        !current_is_copy(s);
    else current.implied = may_omit;
    break;
  }
  return current;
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
  bool unwinding = opening && s->html_start;
  s->html_start = false;
  bool template_parent = valid[BEGIN_TEMPLATE];
  if (opening && template_parent && s->template_mode == TEMPLATE_INITIAL)
    s->template_mode = (uint8_t)template_mode_for_start(tag);
  CurrentEnd current =
    current_end(s, lexer, valid, name, closing, eof, unwinding);
  if (opening) {
    if (tag == TAG_frameset && !s->frameset_disallowed) {
      if (valid[EXPLICIT_BEGIN_BODY]) {
        if (valid[TRAILING_START]) s->resume_tag = RESUME_INVALID;
        return begin_document_section(s, lexer, tag, EXPLICIT_BEGIN_BODY);
      }
      if (
        current.can_close &&
        (s->open[TAG_body] || s->body_ended) &&
        (s->frameset_root || valid[BEGIN_HTML] || valid[BEGIN_MATH_TEXT])
      ) {
        s->frameset_root = true;
        return begin_end(
          s,
          lexer,
          current.boundary,
          current.omit_at_parent_end ? FINISHED : current.fallback,
          NULL
        );
      }
    }
    if (valid[AFTER_FRAMESET_NOFRAMES] && tag == TAG_noframes)
      return begin_element(s, lexer, name, AFTER_FRAMESET_NOFRAMES, false);
    uint8_t ignored_token = tags[tag].kind == VOID ? KIND_VOID : IGNORED_START;
    if (valid[TRAILING_START] && tag != TAG_html) {
      if (s->frameset_root) {
        s->pending_token = ignored_token;
        return emit(lexer, TRAILING_START);
      }
      if (ignored_start(s, tag, valid)) return emit(lexer, TRAILING_START);
    }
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
      return emit(lexer, ignored_token);
    }
  } else if (closing && s->html_end != tag + 1u) {
    if (valid[FOREIGN_BOUNDARY] && (tag == TAG_p || tag == TAG_br))
      return begin_end(s, lexer, FOREIGN_BOUNDARY, MISSING_END, NULL);
    if (
      (tag == TAG_body || tag == TAG_html) &&
      !foreign_namesake(s, tag) &&
      valid[NESTED_SECTION] &&
      !valid[BOUNDARY_BODY] &&
      !(tag == TAG_html && valid[BOUNDARY_HTML]) &&
      body_in_scope(s)
    ) {
      s->tail_allows_html = tag == TAG_body;
      s->tail_closes_html = valid[BOUNDARY_HTML];
      return emit(
        lexer,
        misnested_document_end(s) ? MISNESTED_SECTION : NESTED_SECTION
      );
    }
    if (formatting_id(tag) && !s->region && !s->planning) {
      for (unsigned k = 0; k < 4; k++) {
        if (!valid[USE_ACCEPTED + k]) continue;
        unsigned id = formatting_id(tag);
        next_format_result(s, lexer, tag, 0);
        if (k == 3) {
          if (s->displaced[id]) {
            s->displaced[id] = 1;
            close_displaced(s, id);
          }
          return emit(lexer, USE_REPROCESS);
        }
        if (s->displaced[id]) close_displaced(s, id);
        s->pending_token = (uint8_t)(k == 2 ? STRAY_END
            : k == 1                        ? NESTED_ELEMENT
                                            : RECONSTRUCTED_END);
        return emit(lexer, USE_ACCEPTED + k);
      }
    }
    if (
      s->displaced_names &&
      valid[RECONSTRUCTED_END] &&
      !foreign_namesake(s, tag)
    ) {
      unsigned id = formatting_id(tag);
      if (id && s->displaced[id]) {
        uint16_t bit = (uint16_t)(1u << id);
        if ((s->format_context >> 32) & bit)
          return valid[STRAY_END] && emit(lexer, STRAY_END);
        if (written_above_copy(s, id) && current.can_close)
          return begin_end(s, lexer, current.boundary, current.fallback, NULL);
        unsigned token = displaced_end_token(s, id);
        if (!valid[token]) return false;
        token = forecast_end(s, lexer, tag, token);
        probe_format_end(s->planning, tag);
        close_displaced(s, id);
        return emit(lexer, token);
      }
    }
    if (valid[STRAY_END] && stray_end(s, name, current.can_close, valid)) {
      if (tag == TAG_other && s->arbitrary_depth) s->owners.closing++;
      if (tag == TAG_br && body_characters(s, valid) && !valid[FRAMESET_TEXT]) {
        s->frameset_disallowed = true;
        reconstruct_formats(s);
      }
      return emit(
        lexer,
        !s->region && formatting_id(tag)
          ? forecast_end(s, lexer, tag, STRAY_END)
          : STRAY_END
      );
    }
    if (tag != TAG_other && !foreign_namesake(s, tag)) {
      if (
        valid[NESTED_ELEMENT] &&
        (s->scope & FORMAT_BLOCK) &&
        formatting_id(tag) &&
        open_in_scope(s, tag)
      ) {
        probe_adoption(s, tag, name->unfinished);
        probe_format_end(s->planning, tag);
        FormatForecast *f = format_forecast(s);
        FormatEntry *e = f ? forecast_entry(f, tag) : NULL;
        uint64_t blocks = (end_scope(s, tag, false) - s->open[tag]) / 2;
        pop_copies(s);
        if (blocks >= ADOPTION_BLOCKS) {
          s->open[tag] += 2 * ADOPTION_BLOCKS;
          if (e) {
            e->special_depth += ADOPTION_BLOCKS;
            e->written = 0;
            e->open = true;
            if (e->block_count + ADOPTION_BLOCKS <= f->block_count) {
              e->block_count += ADOPTION_BLOCKS;
              e->owner = f->blocks[e->block_count - 1];
              attach_format(f, e->owner, e->serial);
            }
          }
        } else {
          if (e) forecast_remove(f, e);
          set_open(s, tag, true, FORMAT_ENDED);
          if (name->unfinished) s->prefix_format = (uint8_t)formatting_id(tag);
        }
        return emit(lexer, blocks ? NESTED_ELEMENT : RECONSTRUCTED_END);
      }
      if (
        tag == TAG_form &&
        valid[NESTED_ELEMENT] &&
        !valid[FORM_BOUNDARY] &&
        !s->open[TAG_template] &&
        s->form_pointer &&
        open_in_scope(s, TAG_form)
      ) {
        if ((s->scope & IMPLIED_MASK) && !current_is_copy(s))
          return begin_end(s, lexer, current.boundary, current.fallback, NULL);
        s->form_pointer = false;
        s->detached_form = true;
        return emit(lexer, NESTED_ELEMENT);
      }
    }
    // Keep the HTML target when unwinding through foreign namesakes across an integration point.
    if (
      current.can_close &&
      tag != TAG_other &&
      s->foreign[tag] &&
      !foreign_namesake(s, tag) &&
      !(end_barriers(tag, FOREIGN_SCOPE_BOUNDARY) &
        (1u << tags[tag].end_scope)) &&
      html_end_in_scope(s, tag)
    )
      s->html_end = (uint8_t)(tag + 1);
  }
  bool hidden = opening && tag == TAG_input && tag_matches(lexer, HIDDEN_INPUT);
  bool table_rule = opening && fostered(s) && (tag == TAG_form || hidden);
  if (
    current.can_close &&
    (!opening ||
      (!table_rule &&
        (current.implied ||
          (!valid[FOREIGN_BOUNDARY] && closes_scoped(s, tag)))))
  ) {
    if (opening && tag == TAG_select && (s->scope & SELECT))
      s->ignore_select = true;
    if (opening && s->region) s->html_start = true;
    begin_end(
      s,
      lexer,
      current.boundary,
      current.fallback,
      closing ? name : NULL
    );
    if (current.omit_at_parent_end)
      s->label.following_start = (uint8_t)(tag + 1);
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
  if (valid[TABLE_ELEMENT] && !table_child(s, tag, valid))
    return begin_element(s, lexer, name, TABLE_ELEMENT, hidden);
  for (unsigned context = BEGIN_HTML; context <= BEGIN_TEMPLATE; context++)
    if (valid[context]) return begin_element(s, lexer, name, context, hidden);
  return false;
}

enum StartCompletion { REPROCESS_START = 8, OMIT_CURRENT_END = 16 };

static unsigned start_completions(
  const Scanner *s,
  TSLexer *lexer,
  const bool *valid,
  const TagName *prefix
) {
  unsigned repairs = s->name_prefix;
  for (
    int i = TAG_other; i >= 0 && (repairs & START_REPAIRS) != START_REPAIRS; i--
  ) {
    enum Tag tag = (enum Tag)i;
    if (tag != TAG_other && !extends_name(prefix, tag)) continue;
    Scanner trial = *s;
    trial.planning = NULL;
    if (!element_boundary(
          &trial,
          lexer,
          valid,
          &(TagName){.tag = tag},
          false,
          false
        ))
      continue;
    if (trial.label.stage == POPPING) {
      repairs |= REPROCESS_START;
      if (trial.label.fallback == FINISHED) repairs |= OMIT_CURRENT_END;
    } else {
      unsigned token = lexer->result_symbol;
      if (
        token != IGNORED_START && token != KIND_VOID && token != TRAILING_START
      )
        repairs |= AVOIDS_IGNORED_START;
      if (token != TABLE_ELEMENT) repairs |= AVOIDS_MISPLACED_TABLE;
    }
  }
  return repairs;
}

static bool tag_boundary(
  Scanner *s,
  TSLexer *lexer,
  const bool *valid,
  const TagName *name,
  bool closing,
  bool eof,
  bool section
) {
  if (valid[RESUME_AT_TAG]) {
    if (eof) return emit(lexer, TAIL_END);
    if (name->tag == TAG_html) {
      if (!closing) return emit(lexer, IGNORED_START);
      if (s->tail_allows_html) {
        s->tail_allows_html = false;
        return emit(lexer, s->tail_closes_html ? TAIL_END : TAIL_HTML);
      }
    }
    s->resume_tag = name->unfinished &&
        (!closing || s->tail_allows_html) &&
        extends_name(name, TAG_html)
      ? RESUME_INCOMPLETE
      : RESUME_INVALID;
    return emit(lexer, RESUME_AT_TAG);
  }
  bool frameset_end_html = valid[TAIL_HTML] && s->tail_allows_html;
  if (frameset_end_html && closing && name->tag == TAG_html) {
    s->tail_allows_html = false;
    return emit(lexer, TAIL_HTML);
  }
  if (valid[MISSING_ROW])
    return emit(lexer, name->unfinished ? MISSING_ROW_PREFIX : MISSING_ROW);

  unsigned repairs = 0;
  if (name->unfinished) {
    if (
      valid[TRAILING_PREFIX] &&
      (closing ? (valid[BOUNDARY_HTML] || frameset_end_html) &&
            extends_name(name, TAG_html)
               : extends_name(name, TAG_html) ||
            (valid[AFTER_FRAMESET_NOFRAMES] &&
              extends_name(name, TAG_noframes)))
    )
      return emit(lexer, TRAILING_PREFIX);
    if (!closing)
      repairs =
        section ? START_REPAIRS : start_completions(s, lexer, valid, name);
    else if (!s->name_prefix && !valid[DOCTYPE_ABSENT] && !valid[DOCTYPE_EOF])
      s->name_prefix =
        end_can_match(s, name, valid, section) ? CAN_MATCH_END : NO_END_MATCH;
  }

  bool found = section
    ? document_section(s, lexer, valid, name->tag, closing, eof)
    : element_boundary(s, lexer, valid, name, closing, eof);
  if (!found || !name->unfinished) return found;
  if (s->label.stage == POPPING) {
    // A different name can stay in a child that this spelling closes.
    // Keep that witness while the same tag is reprocessed in its parent.
    if (!closing) s->name_prefix = (uint8_t)(repairs & START_REPAIRS);
    if (
      s->label.fallback == MISSING_END &&
      (closing || (repairs & (START_REPAIRS | OMIT_CURRENT_END)))
    )
      s->label.fallback = UNFINISHED_ELEMENT;
    return true;
  }
  unsigned token = lexer->result_symbol;
  unsigned marker = 0;
  switch (token) {
    case USE_CROSSING:
      s->pending_token = NESTED_ELEMENT_PREFIX;
      break;
    case USE_STRAY:
      if (s->name_prefix == CAN_MATCH_END) s->pending_token = STRAY_PREFIX;
      break;
    case NESTED_ELEMENT:
      marker = NESTED_ELEMENT_PREFIX;
      break;
    case MISNESTED_SECTION:
      marker = NESTED_SECTION_PREFIX;
      break;
    case STRAY_END:
      if (s->name_prefix == CAN_MATCH_END) marker = STRAY_PREFIX;
      break;
    case TRAILING_START:
      s->name_prefix = (uint8_t)(repairs & START_REPAIRS);
      break;
    case IGNORED_START:
    case KIND_VOID:
      if (repairs & (AVOIDS_IGNORED_START | REPROCESS_START))
        marker = IGNORED_PREFIX;
      break;
    case TABLE_ELEMENT:
      if (repairs & (AVOIDS_MISPLACED_TABLE | REPROCESS_START))
        marker = MISPLACED_TABLE_PREFIX;
      break;
    case AFTER_HEAD_ELEMENT:
      marker = AFTER_HEAD_PREFIX;
      break;
    default:
      break;
  }
  if (!marker || !valid[marker]) return true;
  s->pending_token = (uint8_t)token;
  return emit(lexer, marker);
}

static bool possible_late_frameset(TSLexer *lexer) {
  spaces(lexer);
  int32_t first = lexer->lookahead;
  if (first != '<' && first != '&' && first != 0 && !decode_error(first)) {
    advance(lexer);
    return false;
  }
  while (!lexer->eof(lexer)) {
    int32_t c = lexer->lookahead;
    advance(lexer);
    if (
      c == '<' &&
      take(lexer, "frameset", true) &&
      (tag_end(lexer->lookahead) || lexer->eof(lexer))
    )
      return true;
  }
  return false;
}

static bool scan_structure(Scanner *s, TSLexer *lexer, const bool *valid) {
  if (s->label.stage != IDLE) return match_name(s, lexer, valid);
  bool section = valid[DOCTYPE_ABSENT] ||
    valid[DOCTYPE_EOF] ||
    valid[IMPLY_HTML] ||
    valid[IMPLY_HEAD] ||
    valid[IMPLY_BODY];
  if (!section) {
    unsigned tail = s->frameset_root ? AFTER_FRAMESET : AFTER_BODY;
    if (valid[tail]) {
      if (tail == AFTER_BODY) {
        s->body_ended = true;
        if (
          valid[POSSIBLE_LATE_FRAMESET] &&
          !s->frameset_disallowed &&
          possible_late_frameset(lexer)
        )
          tail = POSSIBLE_LATE_FRAMESET;
      }
      return emit(lexer, tail);
    }
    if (valid[EMPTY_BOUNDARY])
      return begin_end(s, lexer, EMPTY_BOUNDARY, FINISHED, NULL);
    for (unsigned i = 0; i < TAG_COUNT; i++) {
      unsigned body = tags[i].body;
      if (body && valid[body])
        return raw_body(s, lexer, valid, (enum Tag)i, body);
    }
  }
  bool eof = lexer->eof(lexer), closing = false;
  if (eof && valid[TABLE_RUN_END]) return emit(lexer, TABLE_RUN_END);
  TagName name = {.tag = TAG_other};
  if (!eof) {
    if (lexer->lookahead != '<') {
      if (space(lexer->lookahead)) return false;
      return section
        ? document_section(s, lexer, valid, TAG_other, false, false)
        : text_boundary(s, lexer, valid, false);
    }
    advance(lexer);
    if (
      valid[TABLE_RUN_END] &&
      (lexer->lookahead == '!' || lexer->lookahead == '?')
    )
      return emit(lexer, TABLE_RUN_END);
    if (lexer->lookahead == '!' || lexer->lookahead == '?')
      return markup_open(s, lexer, valid);
    closing = lexer->lookahead == '/';
    if (closing) advance(lexer);
    if (
      valid[TABLE_RUN_END] &&
      (alpha(lexer->lookahead) ||
        (closing && !lexer->eof(lexer) && lexer->lookahead != '>'))
    )
      return emit(lexer, TABLE_RUN_END);
    if (!alpha(lexer->lookahead)) {
      unsigned token = lexer->eof(lexer) ? UNFINISHED_OPEN
        : !closing                       ? INVALID_OPEN
        : lexer->lookahead == '>'        ? EMPTY_END_NAME
                                         : BAD_END_OPEN;
      bool text = token == INVALID_OPEN || token == UNFINISHED_OPEN;
      if (text && buffers_table_text(s, valid))
        return emit(
          lexer,
          token == UNFINISHED_OPEN ? TABLE_PREFIX_RUN : TABLE_MIXED_RUN
        );
      if (token == UNFINISHED_OPEN) {
        if (valid[DOCTYPE_EOF]) return emit(lexer, DOCTYPE_EOF);
        if (valid[TRAILING_PREFIX]) return emit(lexer, TRAILING_PREFIX);
      }
      if (text && section)
        return document_section(s, lexer, valid, TAG_other, false, false);
      if (!valid[token])
        return !section &&
          text_boundary(s, lexer, valid, token == UNFINISHED_OPEN);
      if (token == EMPTY_END_NAME) advance(lexer);
      if (text && body_characters(s, valid)) s->frameset_disallowed = true;
      lexer->mark_end(lexer);
      return emit(lexer, token);
    }
  }
  bool result = (eof || read_label(lexer, &name)) &&
    tag_boundary(s, lexer, valid, &name, closing, eof, section);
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

enum LabelFlag {
  LABEL_STAGE_MASK = 3,
  LABEL_SCOPE_DIGIT_SHIFT = 2,
  LABEL_SCOPE_DIGIT_MASK = 7,
  LABEL_FORM_WORD = 32,
  LABEL_MATCHES_OTHER = 64,
  LABEL_PREPARE_OWNER = 128
};

static char *write_label(char *p, const Label *label) {
  *p++ = (char)(label->stage |
    ((unsigned)label->scope_digit << LABEL_SCOPE_DIGIT_SHIFT) |
    (label->form_word ? LABEL_FORM_WORD : 0) |
    (label->matches_other ? LABEL_MATCHES_OTHER : 0) |
    (label->prepare_owner ? LABEL_PREPARE_OWNER : 0));
  *p++ = (char)label->end_id;
  *p++ = (char)label->following_start;
  if (label->form_word) {
    *p++ = (char)label->form_word;
    for (unsigned i = 0; i < label->form_word; i++)
      p = put_number(p, label->form_words[i]);
  }
  p = put_number(p, label->frame);
  p = put_number(p, label->kind);
  p = put_number(p, label->fallback);
  return put_number(p, label->save);
}

static void read_saved_label(Label *label, const char *p, const char *end) {
  if (end - p < 3) return;
  unsigned flags = (uint8_t)*p++;
  Label value = {
    .stage = flags & LABEL_STAGE_MASK,
    .scope_digit = (flags >> LABEL_SCOPE_DIGIT_SHIFT) & LABEL_SCOPE_DIGIT_MASK,
    .matches_other = (flags & LABEL_MATCHES_OTHER) != 0,
    .prepare_owner = (flags & LABEL_PREPARE_OWNER) != 0,
    .end_id = (uint8_t)p[0],
    .following_start = (uint8_t)p[1]
  };
  p += 2;
  if (flags & LABEL_FORM_WORD) {
    if (p == end) return;
    value.form_word = (uint8_t)*p++;
    if (value.form_word > FORM_WORDS) return;
    for (unsigned i = 0; i < value.form_word; i++)
      if (!get_number(&p, end, UINT64_MAX, &value.form_words[i])) return;
  }
  uint64_t kind, fallback, save;
  if (
    value.scope_digit > RESTORE_6 - RESTORE_0 + 1 ||
    !get_number(&p, end, UINT64_MAX, &value.frame) ||
    !get_number(&p, end, UINT16_MAX, &kind) ||
    !get_number(&p, end, UINT16_MAX, &fallback) ||
    !get_number(&p, end, SCOPE_MASK, &save) ||
    p != end
  )
    return;
  value.kind = (uint16_t)kind;
  value.fallback = (uint16_t)fallback;
  value.save = (uint32_t)save;
  *label = value;
}

enum Phase {
  PHASE_WINDOW,
  PHASE_LABEL,
  PHASE_SPAN,
  PHASE_NAME,
  PHASE_FORMAT_HINTS
};
enum { HINT_BATCH = 32, HINT_TEMPLATE = 64 };
enum { DENSE_LAYOUT = 1, MARKER_SUFFIX = 2, CACHED_HINTS = 4 };
enum StateFlag {
  FLAG_SCRIPT = 3,
  FLAG_IGNORE_SELECT = 4,
  FLAG_FRAMESET_ROOT = 8,
  FLAG_OWNERS = 16,
  FLAG_FORM_POINTER = 32,
  FLAG_FRAMESET_DISALLOWED = 64,
  FLAG_PLAINTEXT = 128
};
enum DocumentFlag {
  DOCUMENT_NON_QUIRKS = 1,
  DOCUMENT_DETACHED_FORM = 2,
  DOCUMENT_TAIL_ALLOWS_HTML = 4,
  DOCUMENT_RESUME_TAG_SHIFT = 3,
  DOCUMENT_RESUME_TAG_MASK = 3,
  DOCUMENT_HTML_START = 32,
  DOCUMENT_BODY_ENDED = 64,
  DOCUMENT_TAIL_CLOSES_HTML = 128
};
enum {
  MODE_TEMPLATE_MASK = 7,
  MODE_NAME_PREFIX_SHIFT = 3,
  MODE_NAME_PREFIX_MASK = 7,
  MODE_ARBITRARY_PREFIX = 64,
  MODE_PENDING_TOKEN = 128
};

static char *
write_hint_batch(char *buffer, FormatHints hints, bool template_body) {
  buffer = put_number(buffer, hints.count);
  *buffer++ = (char)(hints.period | (template_body ? HINT_TEMPLATE : 0));
  return put_number(buffer, hints.bits);
}

static bool read_hint_batch(
  const char **buffer,
  const char *end,
  uint32_t remaining,
  FormatHints *hints,
  bool *template_body
) {
  uint64_t count, bits;
  if (!get_number(buffer, end, remaining, &count) || *buffer == end)
    return false;
  unsigned flags = (uint8_t)*(*buffer)++;
  unsigned period = flags & ~(unsigned)HINT_TEMPLATE;
  if (
    period > HINT_BATCH ||
    (!period && count > HINT_BATCH) ||
    !get_number(buffer, end, UINT64_MAX, &bits)
  )
    return false;
  *hints = (FormatHints){
    .count = (uint32_t)count,
    .bits = bits,
    .period = (uint8_t)period
  };
  if (template_body) *template_body = (flags & HINT_TEMPLATE) != 0;
  return true;
}

static char *write_phase(const Scanner *s, char *buffer) {
  if (s->hint_remaining) {
    *buffer++ = PHASE_FORMAT_HINTS;
    buffer = put_number(buffer, s->hint_remaining);
    return write_hint_batch(buffer, s->hints, s->hint_template);
  }
  if (s->label.stage != IDLE) {
    buffer[0] = PHASE_LABEL;
    return write_label(buffer + 1, &s->label);
  }
  if (s->name_active) {
    buffer[0] = PHASE_NAME;
    buffer[1] = (char)s->name_active;
    memcpy(buffer + 2, &s->name_remaining, 4);
    return buffer + 6;
  }
  if (s->span_token) {
    buffer[0] = PHASE_SPAN;
    buffer[1] = (char)s->span_token;
    memcpy(buffer + 2, &s->span_length, 4);
    buffer[6] = (char)s->following_token;
    buffer[7] = (char)s->following_length;
    return buffer + 8;
  }
  if (!s->remaining) return buffer;
  *buffer++ = PHASE_WINDOW;
  memcpy(buffer, &s->remaining, 4);
  memcpy(buffer + 4, &s->base, 4);
  unsigned bytes = (s->remaining - s->base + 7) / 8;
  memcpy(buffer + 8, s->duplicate, bytes);
  return buffer + 8 + bytes;
}

// Save only whole runs so the next child can resume from its parent.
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

static unsigned write_change_header(const Scanner *s, char *buffer) {
  char *h = put_number(buffer, s->change_skip);
  h = put_number(h, s->change_left);
  h = put_number(h, 4u * s->change_period + s->change_key);
  if (s->change_order.names) {
    h = put_number(h, s->change_order.open);
    memcpy(h, &s->change_order.names, 8);
    h += 8;
  } else {
    h = put_number(h, s->change_index);
    if (s->change_key == CHANGE_CHOICES) {
      h = put_number(h, s->change_cycle);
      h = put_number(h, 2u * s->change_features + s->change_rebuilt);
      *h++ = (char)((s->change_width - 1) * 16 + s->change_phase);
      memcpy(h, &s->change_contexts, 8);
      h += 8;
    }
  }
  return (unsigned)(h - buffer);
}

static unsigned
write_scanner_state(const Scanner *s, char *buffer, bool fixed_only) {
  if (!s) return 0;
  char *start = buffer;
  memcpy(buffer, &s->scope, sizeof(s->scope));
  buffer += sizeof(s->scope);
  const Owners *owners = &s->owners;
  bool has_owners = owners->owner ||
    owners->closing ||
    owners->repeat ||
    owners->offset < owners->size;
  unsigned flags = s->script |
    (s->ignore_select ? FLAG_IGNORE_SELECT : 0) |
    (s->frameset_root ? FLAG_FRAMESET_ROOT : 0) |
    (has_owners ? FLAG_OWNERS : 0) |
    (s->form_pointer ? FLAG_FORM_POINTER : 0) |
    (s->frameset_disallowed ? FLAG_FRAMESET_DISALLOWED : 0) |
    (s->plaintext ? FLAG_PLAINTEXT : 0);
  *buffer++ = (char)flags;
  unsigned document_flags = (s->non_quirks ? DOCUMENT_NON_QUIRKS : 0) |
    (s->detached_form ? DOCUMENT_DETACHED_FORM : 0) |
    (s->tail_allows_html ? DOCUMENT_TAIL_ALLOWS_HTML : 0) |
    ((unsigned)s->resume_tag << DOCUMENT_RESUME_TAG_SHIFT) |
    (s->html_start ? DOCUMENT_HTML_START : 0) |
    (s->body_ended ? DOCUMENT_BODY_ENDED : 0) |
    (s->tail_closes_html ? DOCUMENT_TAIL_CLOSES_HTML : 0);
  *buffer++ = (char)document_flags;
  *buffer++ = (char)s->start_name_issue;
  *buffer++ = (char)s->region;
  *buffer++ = (char)s->html_end;
  *buffer++ = (char)s->prefix_format;
  *buffer++ = (char)(s->template_mode |
    (s->name_prefix << MODE_NAME_PREFIX_SHIFT) |
    (owners->prefix_match ? MODE_ARBITRARY_PREFIX : 0) |
    (s->pending_token ? MODE_PENDING_TOKEN : 0));
  if (s->pending_token) *buffer++ = (char)s->pending_token;
  char *layout = buffer++;
  *layout = 0;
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
  if (buffer - entries > DENSE_NAMES) {
    *layout = DENSE_LAYOUT;
    buffer = entries;
    char *high = buffer;
    memset(high, 0, TAG_BYTES);
    buffer += TAG_BYTES;
    for (unsigned i = 0; i < TAG_other; i++) {
      *buffer++ = (char)s->foreign[i];
      if (tags[i].kind == VOID || tags[i].kind == FOREIGN) continue;
      uint64_t stamp = s->open[i] / 2;
      uint32_t low = (uint32_t)stamp;
      memcpy(buffer, &low, 4);
      buffer += 4;
      if (stamp >> 32) high[i / 8] |= (char)(1u << (i % 8));
    }
  }
  if (
    buffer == entries &&
    !s->region &&
    !s->html_end &&
    !s->prefix_format &&
    !s->displaced_names &&
    !s->listed_formats &&
    !s->marker_ends &&
    !s->unchecked_formats &&
    !s->removal_child &&
    !s->hint_remaining &&
    !s->hint_skip &&
    !s->change_left &&
    !document_flags &&
    !s->start_name_issue &&
    !s->template_mode &&
    !s->pending_token &&
    !s->name_prefix &&
    !s->arbitrary_depth &&
    !flags &&
    !s->scope &&
    !s->remaining &&
    !s->span_token &&
    !s->name_active &&
    s->label.stage == IDLE
  )
    return 0;
  if (s->open[TAG_form]) {
    buffer = put_number(buffer, s->form_level);
    buffer = put_number(buffer, s->form_floor);
    buffer = put_number(buffer, s->foreign_level);
    if (s->foreign_level) {
      buffer = put_number(buffer, s->foreign_floor);
      for (unsigned i = 0; i < TAG_BYTES; i++)
        *buffer++ = (char)(s->form_names[i / 8] >> (8 * (i % 8)));
    }
  }
  buffer =
    put_number(buffer, (uint64_t)s->hint_skip * 2 + (s->change_left != 0));
  buffer = put_number(
    buffer,
    s->removal_child ? 2 * (uint64_t)s->removal_child + 1
                     : 2 * (uint64_t)s->unchecked_formats
  );
  memcpy(buffer, &s->listed_formats, 2);
  buffer += 2;
  memcpy(buffer, &s->displaced_names, 2);
  buffer += 2;
  if (s->displaced_names) {
    buffer = put_number(buffer, s->format_context);
    memcpy(buffer, &s->format_order, 8);
    buffer += 8;
    memcpy(buffer, &s->reconstructed, 2);
    buffer += 2;
    for (unsigned i = 1; i < FORMAT_IDS; i++)
      if (s->displaced_names & (1u << i))
        buffer = put_number(buffer, s->displaced[i]);
  }
  buffer = put_number(buffer, s->arbitrary_depth);
  for (unsigned i = 0; i < END_ANY; i++)
    buffer = put_number(buffer, s->end_depth[i]);
  if (has_owners) {
    char *length = buffer++;
    buffer = write_phase(s, buffer);
    *length = (char)(buffer - length - 1);
    buffer = put_number(buffer, owners->closing);
    buffer = put_number(buffer, owners->owner);
    buffer = put_number(buffer, owners->previous);
    buffer = put_number(buffer, owners->step);
    buffer = put_number(buffer, owners->repeat);
  } else buffer = write_phase(s, buffer);
  unsigned available =
    TREE_SITTER_SERIALIZATION_BUFFER_SIZE - (unsigned)(buffer - start);
  if (fixed_only) return available;
  uint32_t left = s->change_left;
  char header[MAX_CHOICE_TRAILER];
  unsigned header_size = left ? write_change_header(s, header) : 0;
  unsigned bytes = change_bytes(s);
  unsigned change_size = left ? header_size + bytes + 2 : 0;
  if (change_size > available) return 0;
  available -= change_size;
  bool keep_ends = s->marker_ends && available >= 4;
  if (keep_ends) available -= 4;
  unsigned hints = s->hint_size - s->hint_offset;
  if (available <= 2) hints = 0;
  else if (hints > available - 2) hints = available - 2;
  if (hints) available -= hints + 2;
  const char *cache = s->owner_cache + owners->offset;
  unsigned size = owners->size - owners->offset;
  if (size > available) size = complete_runs(cache, available);
  memcpy(buffer, cache, size);
  buffer += size;
  if (left) {
    memcpy(buffer, header, header_size);
    buffer += header_size;
    memcpy(buffer, s->change_pattern, bytes);
    buffer += bytes;
    uint16_t length = (uint16_t)change_size;
    memcpy(buffer, &length, 2);
    buffer += 2;
  }
  if (hints) {
    *layout |= CACHED_HINTS;
    memcpy(buffer, s->hint_cache + s->hint_offset, hints);
    buffer += hints;
    uint16_t n = (uint16_t)hints;
    memcpy(buffer, &n, 2);
    buffer += 2;
  }
  if (keep_ends) {
    *layout |= MARKER_SUFFIX;
    memcpy(buffer, &s->marker_ends, 2);
    buffer += 2;
    memcpy(buffer, &s->starts_after_clear, 2);
    buffer += 2;
  }
  return (unsigned)(buffer - start);
}
unsigned
tree_sitter_html_external_scanner_serialize(void *payload, char *buffer) {
  return write_scanner_state(payload, buffer, false);
}

// A live plan must itself round-trip, including when parsing changes the space
// used by open elements or starts a duplicate-attribute window.
static void fit_format_changes(Scanner *s) {
  if (s->change_key != CHANGE_CHOICES) return;
  unsigned bytes = change_bytes(s);
  if (bytes + MAX_CHOICE_TRAILER <= MIN_CHANGE_BYTES + SHORT_CHANGE_TRAILER)
    return;
  char scratch[TREE_SITTER_SERIALIZATION_BUFFER_SIZE];
  unsigned available = write_scanner_state(s, scratch, true);
  if (bytes + write_change_header(s, scratch) + 2 <= available) return;

  unsigned start = s->change_cycle ? 0 : s->change_index;
  unsigned bits = s->change_period - start;
  if (!s->change_cycle) s->change_index = 0;
  unsigned table_bytes = choice_table_bytes(s);
  // Preserve the possible results in preference to ranks that resolve just
  // one occurrence. If the table itself does not fit, merge columns by union.
  s->change_period = 0;
  while (table_bytes + write_change_header(s, scratch) + 2 > available) {
    unsigned features = s->change_features;
    unsigned columns = 1u << bit_count(features);
    unsigned half = columns / 2;
    unsigned highest = features;
    while (highest & (highest - 1)) highest &= highest - 1;
    s->change_features &= (uint16_t)~highest;
    unsigned slots = s->change_width * half;
    memset(scratch, 0, (slots + 1) / 2);
    for (unsigned i = 0; i < slots; i++) {
      unsigned from = (i / half) * columns + i % half;
      unsigned mask = slot_mask(s->change_pattern, from) |
        slot_mask(s->change_pattern, from + half);
      scratch[i / 2] |= (char)(mask << (4 * (i % 2)));
    }
    table_bytes = (slots + 1) / 2;
    memcpy(s->change_pattern, scratch, table_bytes);
    bits = s->change_index = s->change_cycle = 0;
  }
  unsigned room = available - table_bytes - write_change_header(s, scratch) - 2;
  if (bits > 8 * room) bits = 8 * room;
  s->change_period = (uint16_t)bits;
  while (change_bytes(s) + write_change_header(s, scratch) + 2 > available) {
    bits = 8 * ((bits - 1) / 8);
    s->change_period = (uint16_t)bits;
  }
  if (!start || !bits) return;
  uint8_t *ranks = s->change_pattern + table_bytes;
  memset(scratch, 0, (bits + 7) / 8);
  for (unsigned i = 0; i < bits; i++) {
    unsigned k = start + i;
    scratch[i / 8] |= (char)(((ranks[k / 8] >> (k % 8)) & 1) << (i % 8));
  }
  memcpy(ranks, scratch, (bits + 7) / 8);
}

void tree_sitter_html_external_scanner_deserialize(
  void *payload,
  const char *buffer,
  unsigned size
) {
  Scanner *s = payload;
  if (!s) return;
  memset(s, 0, offsetof(Scanner, owner_cache));
  if (size < 12 + TAG_BYTES || size > TREE_SITTER_SERIALIZATION_BUFFER_SIZE)
    return;
  const char *end = buffer + size;
  memcpy(&s->scope, buffer, sizeof(s->scope));
  s->scope &= SCOPE_MASK;
  buffer += sizeof(s->scope);
  unsigned flags = (uint8_t)*buffer++;
  unsigned document_flags = (uint8_t)*buffer++;
  s->non_quirks = (document_flags & DOCUMENT_NON_QUIRKS) != 0;
  s->detached_form = (document_flags & DOCUMENT_DETACHED_FORM) != 0;
  s->tail_allows_html = (document_flags & DOCUMENT_TAIL_ALLOWS_HTML) != 0;
  s->resume_tag = (uint8_t)((document_flags >> DOCUMENT_RESUME_TAG_SHIFT) &
    DOCUMENT_RESUME_TAG_MASK);
  s->html_start = (document_flags & DOCUMENT_HTML_START) != 0;
  s->body_ended = (document_flags & DOCUMENT_BODY_ENDED) != 0;
  s->tail_closes_html = (document_flags & DOCUMENT_TAIL_CLOSES_HTML) != 0;
  s->start_name_issue = (uint8_t)*buffer++;
  if (s->start_name_issue != SELECT_NAME && s->start_name_issue != RUBY_NAME)
    s->start_name_issue = 0;
  s->script = (uint8_t)(flags & FLAG_SCRIPT);
  s->ignore_select = (flags & FLAG_IGNORE_SELECT) != 0;
  s->frameset_root = (flags & FLAG_FRAMESET_ROOT) != 0;
  bool has_owners = (flags & FLAG_OWNERS) != 0;
  s->form_pointer = (flags & FLAG_FORM_POINTER) != 0;
  s->frameset_disallowed = (flags & FLAG_FRAMESET_DISALLOWED) != 0;
  s->plaintext = (flags & FLAG_PLAINTEXT) != 0;
  s->region = (uint8_t)*buffer++;
  s->html_end = (uint8_t)*buffer++;
  s->prefix_format = (uint8_t)*buffer++;
  if (s->prefix_format >= FORMAT_IDS) return;
  unsigned modes = (uint8_t)*buffer++;
  s->template_mode = (uint8_t)(modes & MODE_TEMPLATE_MASK);
  s->name_prefix =
    (uint8_t)((modes >> MODE_NAME_PREFIX_SHIFT) & MODE_NAME_PREFIX_MASK);
  if (modes & MODE_PENDING_TOKEN) {
    if ((size_t)(end - buffer) < TAG_BYTES + 2) return;
    unsigned token = (uint8_t)*buffer++;
    if (token > KIND_VOID) return;
    s->pending_token = (uint8_t)token;
  }
  unsigned layout = (uint8_t)*buffer++;
  if (layout & MARKER_SUFFIX) {
    if (end - buffer < TAG_BYTES + 4) return;
    end -= 4;
    memcpy(&s->marker_ends, end, 2);
    memcpy(&s->starts_after_clear, end + 2, 2);
    layout &= ~(unsigned)MARKER_SUFFIX;
  }
  if (layout & CACHED_HINTS) {
    if (end - buffer < TAG_BYTES + 2) return;
    end -= 2;
    uint16_t n;
    memcpy(&n, end, 2);
    if (end - buffer < TAG_BYTES + n) return;
    end -= n;
    memcpy(s->hint_cache, end, n);
    s->hint_size = n;
    layout &= ~(unsigned)CACHED_HINTS;
  }
  const uint8_t *present = (const uint8_t *)buffer;
  buffer += TAG_BYTES;
  if (layout) {
    if (layout != DENSE_LAYOUT || end - buffer < DENSE_NAMES) return;
    const uint8_t *high = (const uint8_t *)buffer;
    buffer += TAG_BYTES;
    for (unsigned i = 0; i < TAG_other; i++) {
      set_open(s, (enum Tag)i, false, (uint8_t)*buffer++);
      if (tags[i].kind == VOID || tags[i].kind == FOREIGN) continue;
      uint32_t low;
      memcpy(&low, buffer, 4);
      buffer += 4;
      uint64_t stamp = low | ((uint64_t)((high[i / 8] >> (i % 8)) & 1u) << 32);
      if (stamp * 2 > FORMAT_ENDED && !formatting_id((enum Tag)i)) return;
      set_open(s, (enum Tag)i, true, stamp * 2);
    }
  } else
    for (unsigned group = 0; group < TAG_BYTES; group++) {
      for (
        unsigned bits = present[group], tag = group * 8; bits; bits >>= 1, tag++
      ) {
        if (!(bits & 1)) continue;
        uint64_t value;
        if (
          tag >= TAG_other ||
          !get_number(&buffer, end, 2 * FORMAT_ENDED - 3, &value)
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
  if (s->open[TAG_form]) {
    if (!get_number(&buffer, end, UINT32_MAX, &depth)) return;
    s->form_level = (uint32_t)depth;
    if (!get_number(&buffer, end, UINT32_MAX, &depth)) return;
    s->form_floor = (uint32_t)depth;
    if (!get_number(&buffer, end, UINT32_MAX, &depth)) return;
    s->foreign_level = (uint32_t)depth;
    if (s->foreign_level) {
      if (
        !get_number(&buffer, end, UINT32_MAX, &depth) ||
        end - buffer < TAG_BYTES
      )
        return;
      s->foreign_floor = (uint32_t)depth;
      for (unsigned i = 0; i < TAG_BYTES; i++)
        s->form_names[i / 8] |= (uint64_t)(uint8_t)*buffer++ << (8 * (i % 8));
    }
  }
  if (!get_number(&buffer, end, 2 * (uint64_t)UINT32_MAX + 1, &depth)) return;
  s->hint_skip = (uint32_t)(depth / 2);
  if (depth & 1) {
    uint16_t length;
    if (end - buffer < 2) return;
    memcpy(&length, end - 2, 2);
    if (length < 7 || length > end - buffer) return;
    const char *limit = end - 2;
    end -= length;
    const char *data = end;
    uint64_t skip, left, period, index = 0;
    if (
      !get_number(&data, limit, UINT32_MAX, &skip) ||
      !get_number(&data, limit, UINT32_MAX, &left) ||
      !left ||
      !get_number(&data, limit, 32 * sizeof(s->change_pattern) + 3, &period)
    )
      return;
    s->change_key = (uint8_t)(period & 3);
    period /= 4;
    if (
      s->change_key &&
      s->change_key != CHANGE_CHOICES &&
      (!period || period > MIN_CHANGE_BYTES / 4)
    )
      return;
    if (s->change_key == CHANGE_CHOICES) {
      uint64_t cycle, features;
      if (
        period > 8 * sizeof(s->change_pattern) ||
        !get_number(&data, limit, 8 * sizeof(s->change_pattern), &index) ||
        !get_number(&data, limit, 8 * sizeof(s->change_pattern), &cycle) ||
        !get_number(&data, limit, 4u * REBUILT_BIT - 1, &features) ||
        (cycle ? (period > cycle || index >= cycle) : index > period) ||
        limit - data < 9
      )
        return;
      s->change_cycle = (uint16_t)cycle;
      s->change_features = (uint16_t)(features >> 1);
      s->change_rebuilt = (features & 1) != 0;
      unsigned phases = (uint8_t)*data++;
      s->change_width = (uint8_t)(1 + phases / 16);
      s->change_phase = (uint8_t)(phases % 16);
      unsigned table_bytes = choice_table_bytes(s);
      if (
        s->change_phase >= s->change_width ||
        table_bytes + (period + 7) / 8 > sizeof(s->change_pattern) ||
        (size_t)(limit - data) != 8 + table_bytes + (period + 7) / 8
      )
        return;
      memcpy(&s->change_contexts, data, 8);
      data += 8;
      if (!s->change_contexts) return;
    } else if (!period) {
      uint64_t open;
      if (!get_number(&data, limit, UINT32_MAX, &open) || limit - data != 8)
        return;
      s->change_order.open = (uint32_t)open;
      memcpy(&s->change_order.names, data, 8);
      if (!s->change_order.names) return;
      for (uint64_t names = s->change_order.names; names; names >>= 4)
        if (!(names & 15) || (names & 15) >= FORMAT_IDS) {
          s->change_order = (FormatOrder){0};
          return;
        }
      data += 8;
    } else if (
      period > 4 * MIN_CHANGE_BYTES ||
      !get_number(&data, limit, period - 1, &index) ||
      (size_t)(limit - data) != (s->change_key ? 4 * period : (period + 3) / 4)
    )
      return;
    s->change_skip = (uint32_t)skip;
    s->change_left = (uint32_t)left;
    s->change_period = (uint16_t)period;
    s->change_index = (uint16_t)index;
    memcpy(s->change_pattern, data, (size_t)(limit - data));
  }
  if (!get_number(&buffer, end, 2 * (uint64_t)UINT32_MAX + 1, &depth)) return;
  if (depth & 1) s->removal_child = (uint32_t)(depth / 2);
  else s->unchecked_formats = (uint32_t)(depth / 2);
  if (end - buffer < 4) return;
  memcpy(&s->listed_formats, buffer, 2);
  buffer += 2;
  memcpy(&s->displaced_names, buffer, 2);
  buffer += 2;
  if (s->displaced_names) {
    if (
      !get_number(&buffer, end, UINT64_C(0xffffffffffff), &s->format_context) ||
      end - buffer < 10
    )
      return;
    memcpy(&s->format_order, buffer, 8);
    buffer += 8;
    memcpy(&s->reconstructed, buffer, 2);
    buffer += 2;
    for (unsigned i = 1; i < FORMAT_IDS; i++)
      if (s->displaced_names & (1u << i)) {
        if (!get_number(&buffer, end, UINT32_MAX, &depth)) return;
        s->displaced[i] = (uint32_t)depth;
      }
  }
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
  s->owners.prefix_match = (modes & MODE_ARBITRARY_PREFIX) != 0;
  size = (unsigned)(end - buffer);
  if (!size) return;
  switch (*buffer++) {
    case PHASE_LABEL:
      read_saved_label(&s->label, buffer, end);
      return;
    case PHASE_NAME:
      if (
        size == 6 &&
        (uint8_t)buffer[0] >= NAME_ATTRIBUTE &&
        (uint8_t)buffer[0] <= NAME_FRAGMENT_START
      ) {
        s->name_active = (uint8_t)buffer[0];
        memcpy(&s->name_remaining, buffer + 1, 4);
      }
      return;
    case PHASE_SPAN:
      if (size == 8) {
        s->span_token = (uint8_t)buffer[0];
        memcpy(&s->span_length, buffer + 1, 4);
        s->following_token = (uint8_t)buffer[5];
        s->following_length = (uint8_t)buffer[6];
      }
      return;
    case PHASE_FORMAT_HINTS: {
      uint64_t remaining;
      if (
        !get_number(&buffer, end, UINT32_MAX, &remaining) ||
        !read_hint_batch(
          &buffer,
          end,
          (uint32_t)remaining,
          &s->hints,
          &s->hint_template
        )
      )
        return;
      s->hint_remaining = (uint32_t)remaining;
      return;
    }
    case PHASE_WINDOW:
      break;
    default:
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

static bool scan_token(Scanner *s, TSLexer *lexer, const bool *valid) {
  lexer->mark_end(lexer);
  if (valid[FORMAT_READY]) {
    if (s->hint_remaining == UINT32_MAX) {
      s->hint_remaining = 0;
      if (!load_format_hints(s, lexer)) return false;
    }
    if (!s->hint_remaining) {
      s->hint_template = false;
      return emit(lexer, FORMAT_READY);
    }
    if (!s->hints.count && s->hint_offset < s->hint_size) {
      const char *p = s->hint_cache + s->hint_offset;
      if (
        read_hint_batch(
          &p,
          s->hint_cache + s->hint_size,
          s->hint_remaining,
          &s->hints,
          NULL
        )
      )
        s->hint_offset = (uint16_t)(p - s->hint_cache);
      else s->hint_offset = s->hint_size;
    }
    if (!s->hints.count && !load_format_hints(s, lexer)) return false;
    if (!s->hints.count) return false;
    unsigned code = (unsigned)(s->hints.bits & 3);
    s->hints.bits >>= 2;
    if (s->hints.period)
      s->hints.bits |= (uint64_t)code << (2 * (s->hints.period - 1));
    s->hint_remaining--;
    if (!--s->hints.count) s->hints = (FormatHints){0};
    return emit(lexer, HINT_ACCEPTED + code);
  }

  if (
    s->resume_tag &&
    (valid[RESUMED_START] || valid[RESUMED_END]) &&
    lexer->lookahead == '<'
  ) {
    advance(lexer);
    unsigned token = lexer->lookahead == '/' ? RESUMED_END : RESUMED_START;
    if (s->resume_tag == RESUME_INCOMPLETE)
      token = token == RESUMED_END ? RESUMED_END_EOF : RESUMED_START_EOF;
    if (!valid[token]) return false;
    if (token == RESUMED_END || token == RESUMED_END_EOF) advance(lexer);
    lexer->mark_end(lexer);
    s->resume_tag = RESUME_NONE;
    return emit(lexer, token);
  }
  if (
    !s->label.stage &&
    (valid[BOUNDARY] || valid[ANCHOR_BOUNDARY]) &&
    (s->scope & FORMAT_MASK) &&
    !(s->scope & FORMAT_BLOCK)
  ) {
    enum Tag tag = scoped_format(s->scope);
    if (
      tag != TAG_other &&
      !(s->scope & FORMAT_INLINE) &&
      s->open[tag] >= FORMAT_ENDED
    )
      return begin_end(
        s,
        lexer,
        valid[ANCHOR_BOUNDARY] ? ANCHOR_BOUNDARY : BOUNDARY,
        FINISHED,
        NULL
      );
  }
  if (!s->label.stage && valid[BOUNDARY] && (s->scope & FORMAT_INLINE)) {
    unsigned ended = ended_formats(s);
    unsigned before = (s->scope & FORMAT_MASK) >> FORMAT_SHIFT;
    if (ended > before)
      return begin_end(
        s,
        lexer,
        BOUNDARY,
        s->prefix_format && ended == before + 1 ? UNFINISHED_ELEMENT
                                                : MISSING_END,
        NULL
      );
  }
  if (
    s->removal_child == UINT32_MAX &&
    !s->label.stage &&
    (valid[BOUNDARY] || valid[ANCHOR_BOUNDARY])
  )
    return begin_end(
      s,
      lexer,
      valid[ANCHOR_BOUNDARY] ? ANCHOR_BOUNDARY : BOUNDARY,
      MISSING_END,
      NULL
    );
  if (
    !s->open[TAG_a] &&
    !s->removal_child &&
    valid[ANCHOR_BOUNDARY] &&
    !s->label.stage
  )
    return begin_end(s, lexer, ANCHOR_BOUNDARY, MISSING_END, NULL);
  if (s->detached_form && valid[FORM_BOUNDARY] && !s->label.stage)
    return begin_end(s, lexer, FORM_BOUNDARY, FINISHED, NULL);
  if (s->pending_token) {
    unsigned token = s->pending_token;
    if (!valid[token]) return false;
    s->pending_token = token == STRAY_PREFIX ? STRAY_END
      : token == NESTED_ELEMENT_PREFIX       ? NESTED_ELEMENT
                                             : 0;
    return emit(lexer, token);
  }
  if (s->span_token && valid[s->span_token]) {
    unsigned token = s->span_token;
    bool parts = false;
    for (uint32_t i = 0; i < s->span_length && !lexer->eof(lexer); i++) {
      parts |= (token == FIRST_BAD_PI || token == BAD_PI) && bad_input(lexer);
      if (token == CDATA_TEXT && !space(lexer->lookahead))
        s->frameset_disallowed = true;
      advance(lexer);
    }
    if (parts) {
      s->name_active = NAME_FRAGMENT_START;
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
    if (!plan_duplicates(s, lexer, true)) return false;
    return emit(lexer, ATTRIBUTES_BEGIN);
  }
  if (s->remaining && (valid[PLAN_DUPLICATE] || valid[PLAN_PLAIN])) {
    if (s->remaining <= s->base && !plan_duplicates(s, lexer, false))
      return false;
    uint32_t index = s->remaining - 1 - s->base;
    unsigned token = s->duplicate[index / 8] & (1u << (index % 8))
      ? PLAN_DUPLICATE
      : PLAN_PLAIN;
    if (!valid[token]) return false;
    s->remaining--;
    return emit(lexer, token);
  }
  if (
    (valid[TAG_FULL_NAME] || valid[HEADING_NAME]) && alpha(lexer->lookahead)
  ) {
    s->name_prefix = 0;
    unsigned token = valid[HEADING_NAME] ? HEADING_NAME : TAG_FULL_NAME;
    if (s->start_name_issue && valid[s->start_name_issue])
      token = s->start_name_issue;
    s->start_name_issue = 0;
    return scan_name(s, lexer, token, false);
  }
  if (valid[ATTR_FULL_NAME] && !lexer->eof(lexer) && !tag_end(lexer->lookahead))
    return scan_name(s, lexer, ATTR_FULL_NAME, valid[DUPLICATE_NAME_EOF]);
  if (valid[BOGUS_EOF] && lexer->eof(lexer)) return emit(lexer, BOGUS_EOF);
  if (
    valid[ATTR_GAP] &&
    !valid[BARE_TEXT] &&
    !(valid[HAS_ASSIGNMENT] && lexer->lookahead == '=') &&
    !lexer->eof(lexer) &&
    !tag_end(lexer->lookahead)
  )
    return emit(lexer, ATTR_GAP);
  if (valid[BARE_BEGIN] && !word_end(lexer) && !is_quote(lexer->lookahead))
    return emit(lexer, BARE_BEGIN);
  if (valid[DOCTYPE_NO_GAP] && !space(lexer->lookahead))
    return emit(lexer, tag_close(lexer) ? DOCTYPE_NO_GAP : DOCTYPE_GAP);
  if (valid[DOCTYPE_NAME_ABSENT] && tag_close(lexer))
    return emit(
      lexer,
      lexer->eof(lexer) ? DOCTYPE_NAME_EOF : DOCTYPE_NAME_ABSENT
    );
  if ((valid[DOCTYPE_NAME] || valid[DOCTYPE_JUNK]) && !word_end(lexer))
    return scan_doctype_word(s, lexer, valid[DOCTYPE_NAME]);
  if (
    (valid[DOCTYPE_EXTENSION] || valid[SECOND_ID]) && space(lexer->lookahead)
  ) {
    spaces(lexer);
    if (tag_close(lexer)) return false;
    return emit(
      lexer,
      valid[DOCTYPE_EXTENSION] ? DOCTYPE_EXTENSION : SECOND_ID
    );
  }
  if (valid[SECOND_ID] && !tag_close(lexer)) return emit(lexer, SECOND_ID);
  if (valid[SYSTEM_VALUE] && is_quote(lexer->lookahead)) {
    int32_t quote = lexer->lookahead;
    advance(lexer);
    if (take(lexer, "about:legacy-compat", false))
      return (tag_close(lexer) || lexer->lookahead == quote) &&
        emit(lexer, SYSTEM_VALUE);
    return lexer->eof(lexer) && emit(lexer, BAD_SYSTEM_PREFIX);
  }
  if (valid[ID_NO_GAP] && !space(lexer->lookahead))
    return emit(lexer, is_quote(lexer->lookahead) ? ID_GAP : ID_NO_GAP);
  if (valid[ID_MISSING] && tag_close(lexer))
    return emit(lexer, lexer->eof(lexer) ? ID_EOF : ID_MISSING);
  if (valid[ID_QUOTE_ABSENT] && tag_close(lexer))
    return emit(lexer, lexer->eof(lexer) ? ID_QUOTE_EOF : ID_QUOTE_ABSENT);
  if (
    (valid[DOCTYPE_TRAILING] || valid[DOCTYPE_UNQUOTED]) &&
    !word_end(lexer) &&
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
  unsigned markup = valid[BOGUS_TEXT] ? BOGUS_TEXT
    : valid[ID_SINGLE_TEXT]           ? ID_SINGLE_TEXT
    : valid[ID_DOUBLE_TEXT]           ? ID_DOUBLE_TEXT
                                      : 0;
  if (markup && text_character(lexer, markup))
    return text_run(s, lexer, markup);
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
    !valid[BARE_TEXT] &&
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
    buffers_table_text(s, valid) &&
    !lexer->eof(lexer) &&
    lexer->lookahead != '<'
  ) {
    unsigned run = table_character_run(lexer);
    if (run == TABLE_MIXED_RUN) reconstruct_formats(s);
    return emit(lexer, run);
  }
  enum TableTextMode table = table_text_mode(s, valid);
  if (
    lexer->lookahead == '&' &&
    (valid[DATA_REFERENCE] ||
      valid[ATTR_REFERENCE] ||
      valid[SPACE_REFERENCE] ||
      valid[TABLE_REFERENCE] ||
      valid[SPACE_PREFIX_REFERENCE])
  ) {
    if (scan_reference(s, lexer, valid, table)) return true;
    if (
      valid[SPACE_REFERENCE] &&
      (document_section(s, lexer, valid, TAG_other, false, false) ||
        text_boundary(s, lexer, valid, false))
    )
      return true;
    unsigned token = table != ORDINARY_TEXT ? TABLE_AMP
      : valid[FRAMESET_AMP]                 ? FRAMESET_AMP
                                            : LITERAL_AMP;
    if (!valid[token]) return false;
    s->frameset_disallowed = true;
    if (valid[DATA_REFERENCE] && in_body_characters(s, valid))
      reconstruct_formats(s);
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
  unsigned problem = source_problem(lexer);
  unsigned input =
    valid[MISPLACED_SOURCE] && misplaced_input(problem, valid, table)
    ? MISPLACED_SOURCE
    : problem;
  if (input && valid[input]) {
    if (
      problem != NULL_SOURCE &&
      problem != DECODE_ERROR &&
      body_characters(s, valid) &&
      in_body_characters(s, valid) &&
      !valid[TABLE_RUN_END]
    )
      reconstruct_formats(s);
    if (
      problem != DECODE_ERROR &&
      problem != NULL_SOURCE &&
      (valid[CDATA_END] || body_characters(s, valid))
    )
      s->frameset_disallowed = true;
    return input == MISPLACED_SOURCE ? emit(lexer, input)
                                     : input_issue(lexer, input);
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
    if (body_characters(s, valid)) {
      s->frameset_disallowed = true;
      reconstruct_formats(s);
    }
    do {
      advance(lexer);
    } while (
      text_character(lexer, DATA_TEXT) &&
      !(s->frameset_root && space(lexer->lookahead))
    );
    lexer->mark_end(lexer);
    return emit(lexer, AFTER_TEXT);
  }
  if (
    (table != ORDINARY_TEXT || valid[FRAMESET_TEXT]) &&
    text_character(lexer, DATA_TEXT)
  ) {
    bool whitespace = space(lexer->lookahead);
    do {
      advance(lexer);
    } while (
      text_character(lexer, DATA_TEXT) &&
      (table == MISPLACED_ALL ||
        table == REPAIRABLE_RUN ||
        space(lexer->lookahead) == whitespace)
    );
    lexer->mark_end(lexer);
    return emit(
      lexer,
      table == REPAIRABLE_RUN                  ? SPACE_PREFIX_TEXT
        : whitespace && table != MISPLACED_ALL ? DATA_TEXT
        : table != ORDINARY_TEXT               ? TABLE_TEXT
                                               : FRAMESET_TEXT
    );
  }
  for (unsigned token = DATA_TEXT; token <= BARE_TEXT; token++)
    if (valid[token] && text_character(lexer, token)) {
      if (
        token == DATA_TEXT &&
        in_body_characters(s, valid) &&
        !valid[TABLE_RUN_END]
      )
        reconstruct_formats(s);
      return text_run(s, lexer, token);
    }
  if (
    valid[FORMAT_PLAN] &&
    !s->planning &&
    !s->hint_skip &&
    !s->displaced_names &&
    !s->region &&
    lexer->lookahead == '<'
  ) {
    Scanner trial = *s;
    bool found = scan_structure(&trial, lexer, valid);
    if (
      found &&
      (lexer->result_symbol == BEGIN_HTML ||
        lexer->result_symbol == BEGIN_TEMPLATE)
    ) {
      if (
        scan_format_suffix(
          &trial,
          lexer,
          (enum Tag)(trial.label.frame & 255),
          true
        )
      ) {
        s->marker_ends = trial.marker_ends;
        s->starts_after_clear = trial.starts_after_clear;
        s->hint_template = lexer->result_symbol == BEGIN_TEMPLATE;
        s->hint_remaining = UINT32_MAX;
        return emit(lexer, FORMAT_PLAN);
      }
      trial.hint_skip = UINT32_MAX;
    }
    if (found) *s = trial;
    return found;
  }
  return scan_structure(s, lexer, valid);
}

// Read past the lookahead character so edits to any byte invalidate reuse.
bool tree_sitter_html_external_scanner_scan(
  void *payload,
  TSLexer *lexer,
  const bool *valid
) {
  Scanner *s = payload;
  if (!s || valid[ERROR_SENTINEL]) return false;
  bool found = scan_token(s, lexer, valid);
  if (found && s->change_left) fit_format_changes(s);
  if (!lexer->eof(lexer) && lexer->lookahead >= 128) advance(lexer);
  return found;
}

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

static Lookahead lookahead_input(TSLexer *lexer) {
  return (
    Lookahead
  ){.source = lexer,
    .lexer = {
      .advance = lookahead_advance,
      .mark_end = lookahead_end,
      .eof = lookahead_eof
    }};
}

static void free_owner_scan(OwnerScan *plan) {
  while (plan->depth) ts_free(plan->open[--plan->depth].name);
  ts_free(plan->heads);
  ts_free(plan->open);
  ts_free(plan->ends);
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
    if (scan_token(s, &in->lexer, allowed)) {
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

static bool trace_done(const Scanner *s) {
  const OwnerScan *plan = s->planning;
  if (plan->forecast) {
    const FormatForecast *f = plan->forecast;
    if (!f->depth || f->finished) return true;
    if (f->depth == 1 && f->end_count && !f->count && !s->displaced_names)
      return true;
    if (!f->nested_change || f->shadow_depth || s->displaced_names)
      return false;
    // A namesake or marker can hide displaced entries without ending the forecast.
    for (size_t i = 0; i < f->count; i++)
      if (!f->entries[i].written) return false;
    return true;
  }
  const FormattingProbe *p = plan->probe;
  if (!p) return !plan->depth;
  bool shielded = p->markers &&
    s->marker_ends &&
    !(s->starts_after_clear & (1u << formatting_id(p->tag))) &&
    !(s->marker_ends & p->ancestors);
  return !p->depth ||
    p->consumed ||
    p->removal_child ||
    p->equal == NOAHS_ARK ||
    shielded;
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
      if (!p) {
        s->planning->failed = true;
        break;
      }
      states = p;
    }
    states[depth++] = state;
    if (shifted && !lookahead_token(lang, s, in, state, &token)) break;
    if (trace_done(s)) break;
    const TSParseActionEntry *entry =
      lang->parse_actions + transition(lang, state, token);
    if (!entry->entry.count) break;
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
  return !in->failed && !s->planning->failed && trace_done(s);
}

static bool cache_context_cycle(Scanner *s, const FormatForecast *f) {
  size_t count = f->last_change;
  for (unsigned key = CHANGE_NAME; key <= CHANGE_FOLLOWING; key++) {
    for (unsigned width = 1; width <= MIN_CHANGE_BYTES / 4; width++) {
      uint32_t rows[MIN_CHANGE_BYTES / 4] = {0};
      size_t i = 0;
      for (; i < count; i++) {
        const FormatDecision *d = &f->changes[i];
        unsigned column = key == CHANGE_NAME
          ? (d->features & 15u)
          : ((d->features & FOLLOWING_BITS) >> FOLLOWING_SHIFT);
        uint32_t *row = &rows[i % width];
        unsigned prior = (*row >> (2 * column)) & 3;
        if (prior && prior != d->result) break;
        *row |= (uint32_t)d->result << (2 * column);
      }
      if (i != count) continue;
      for (unsigned j = 0; j < 4 * width; j++)
        s->change_pattern[j] = (uint8_t)(rows[j / 4] >> (8 * (j % 4)));
      s->change_key = (uint8_t)key;
      s->change_period = (uint16_t)width;
      return true;
    }
  }
  return false;
}

static size_t correction_period(const FormatDecision *changes, size_t count) {
  if (count > SIZE_MAX / sizeof(uint32_t)) return 0;
  uint32_t *borders = ts_malloc(count * sizeof(*borders));
  if (!borders) return 0;
  borders[0] = 0;
  for (size_t i = 1; i < count; i++) {
    size_t n = borders[i - 1];
    unsigned correction = changes[i].correction;
    while (n && changes[n].correction != correction) n = borders[n - 1];
    borders[i] = (uint32_t)(n + (changes[n].correction == correction));
  }
  size_t period = count - borders[count - 1];
  ts_free(borders);
  return period;
}

enum {
  FORMAT_SIGNATURES = 2 * REBUILT_BIT,
  MAX_CHOICE_SLOTS = 2 * TREE_SITTER_SERIALIZATION_BUFFER_SIZE
};

typedef struct {
  uint64_t bytes, bits;
  unsigned width, features;
  bool relative, repeating;
  uint8_t table[TREE_SITTER_SERIALIZATION_BUFFER_SIZE];
} FormatChoices;

typedef struct {
  uint32_t count;
  uint8_t results, corrections;
} FormatOutcomes;

static void measure_choices(
  FormatChoices *best,
  const FormatOutcomes *projected,
  unsigned width,
  unsigned selected,
  bool relative,
  bool repeating
) {
  unsigned slots = choice_slots(width, selected);
  uint64_t bits = 0;
  for (unsigned i = 0; i < slots; i++) {
    unsigned mask = relative ? projected[i].corrections : projected[i].results;
    bits += (uint64_t)projected[i].count * choice_bits(mask);
  }
  uint64_t bytes = (bits + 7) / 8 + (slots + 1) / 2;
  if (repeating && bits > 8 * TREE_SITTER_SERIALIZATION_BUFFER_SIZE) return;
  if (bytes > best->bytes || (bytes == best->bytes && bits >= best->bits))
    return;
  best->bytes = bytes;
  best->bits = bits;
  best->features = selected;
  best->width = width;
  best->relative = relative;
  best->repeating = repeating;
  memset(best->table, 0, (slots + 1) / 2);
  for (unsigned i = 0; i < slots; i++) {
    unsigned mask = relative ? projected[i].corrections : projected[i].results;
    best->table[i / 2] |= (uint8_t)(mask << (4 * (i % 2)));
  }
}

static bool select_format_choices(
  FormatChoices *best,
  const FormatDecision *changes,
  size_t count,
  bool repeating
) {
  uint16_t index[FORMAT_SIGNATURES] = {0}, signatures[FORMAT_SIGNATURES];
  unsigned distinct = 0, varying = 0;
  for (size_t i = 0; i < count; i++) {
    unsigned f = repeating ? 0 : changes[i].features;
    if (!index[f]) {
      signatures[distinct++] = (uint16_t)f;
      index[f] = (uint16_t)distinct;
      varying |= signatures[0] ^ f;
    }
  }
  FormatOutcomes *observed = ts_calloc(16 * distinct, sizeof(*observed));
  if (!observed) return false;
  for (unsigned width = 1; width <= 16 && width <= count; width++) {
    if (repeating && count % width) continue;
    memset(observed, 0, width * distinct * sizeof(*observed));
    unsigned phase = 0;
    for (size_t i = 0; i < count; i++) {
      const FormatDecision *d = &changes[i];
      unsigned f = repeating ? 0 : d->features;
      FormatOutcomes *cell = &observed[phase * distinct + index[f] - 1];
      cell->count++;
      cell->results |= (uint8_t)(1u << d->result);
      cell->corrections |= (uint8_t)(1u << d->correction);
      if (++phase == width) phase = 0;
    }
    unsigned selected = 0;
    do {
      unsigned columns = 1u << bit_count(selected), slots = width * columns;
      if (slots <= MAX_CHOICE_SLOTS && (slots + 1) / 2 <= best->bytes) {
        FormatOutcomes projected[MAX_CHOICE_SLOTS];
        memset(projected, 0, slots * sizeof(*projected));
        for (unsigned c = 0; c < distinct; c++) {
          unsigned col = choice_column(signatures[c], selected);
          for (unsigned row = 0; row < width; row++) {
            FormatOutcomes *to = &projected[row * columns + col];
            const FormatOutcomes *from = &observed[row * distinct + c];
            to->results |= from->results;
            to->corrections |= from->corrections;
            to->count += from->count;
          }
        }
        if (!repeating)
          measure_choices(best, projected, width, selected, false, false);
        measure_choices(best, projected, width, selected, true, repeating);
      }
      selected = (selected - varying) & varying;
    } while (selected);
  }
  ts_free(observed);
  return true;
}

static bool cache_format_changes(Scanner *s, FormatForecast *f) {
  size_t count = f->last_change;
  if (!count) return true;
  uint32_t end = f->first_change + (uint32_t)count;
  if (
    f->initial_order.names &&
    f->order_start <= f->first_change &&
    f->order_end >= end
  ) {
    s->change_skip = f->order_start;
    s->change_left = end - f->order_start;
    s->change_order = f->initial_order;
    return true;
  }
  size_t period = correction_period(f->changes, count);
  if (!period) return false;
  s->change_skip = f->first_change;
  s->change_left = (uint32_t)count;
  if (period <= 4 * MIN_CHANGE_BYTES) {
    s->change_period = (uint16_t)period;
    memset(s->change_pattern, 0, (period + 3) / 4);
    for (size_t i = 0; i < period; i++)
      s->change_pattern[i / 4] |=
        (uint8_t)(f->changes[i].correction << (2 * (i % 4)));
    return true;
  }
  if (cache_context_cycle(s, f)) return true;

  uint64_t contexts = 0;
  for (size_t i = 0; i < count; i++)
    if (f->changes[i].correction)
      contexts |= UINT64_C(1) << (f->changes[i].features & END_CONTEXT_MASK);
  uint64_t relevant = choice_contexts(contexts);
  size_t used = 0;
  for (size_t i = 0; i < count; i++)
    if (relevant & (UINT64_C(1) << (f->changes[i].features & END_CONTEXT_MASK)))
      f->changes[used++] = f->changes[i];
  if (used != count) {
    period = correction_period(f->changes, used);
    if (!period) return false;
  }
  FormatChoices choices = {.bytes = UINT64_MAX};
  if (
    !select_format_choices(&choices, f->changes, used, false) ||
    (period < used &&
      !select_format_choices(&choices, f->changes, period, true))
  )
    return false;
  size_t entries = choices.repeating ? period : used;
  unsigned table_bytes =
    (choice_slots(choices.width, choices.features) + 1) / 2;
  memcpy(s->change_pattern, choices.table, table_bytes);
  uint8_t *ranks = s->change_pattern + table_bytes;
  unsigned capacity = 8 * ((unsigned)sizeof(s->change_pattern) - table_bytes);
  unsigned bits = choices.bits > capacity ? capacity : (unsigned)choices.bits;
  memset(ranks, 0, (bits + 7) / 8);
  unsigned pos = 0;
  for (size_t i = 0; i < entries && pos < bits; i++) {
    unsigned slot =
      ((unsigned)(i % choices.width) << bit_count(choices.features)) |
      choice_column(f->changes[i].features, choices.features);
    unsigned mask = slot_mask(choices.table, slot);
    unsigned width = choice_bits(mask);
    if (width > bits - pos) width = bits - pos;
    unsigned code =
      choices.relative ? f->changes[i].correction : f->changes[i].result;
    unsigned rank = bit_count(mask & ((1u << code) - 1));
    for (unsigned bit = 0; bit < width; bit++, pos++)
      ranks[pos / 8] |= (uint8_t)(((rank >> bit) & 1) << (pos % 8));
  }
  s->change_key = CHANGE_CHOICES;
  // Absolute results cover every retained decision, including those that
  // agreed with the ordinary scanner during the forecast.
  s->change_contexts = choices.relative ? contexts : relevant;
  s->change_left = (uint32_t)used;
  s->change_width = (uint8_t)choices.width;
  s->change_features = (uint16_t)choices.features;
  s->change_period = (uint16_t)pos;
  s->change_cycle = choices.repeating ? (uint16_t)choices.bits : 0;
  return true;
}

// Read hints in reverse source order to match the grammar stack.
static FormatHints format_hint_batch(const unsigned char *ends, uint32_t n) {
  FormatHints hints = {0};
  unsigned width = n < HINT_BATCH ? n : HINT_BATCH;
  uint32_t count = width;
  if (count < n) {
    unsigned period = 1;
    for (; period < width; period++) {
      unsigned i = period;
      while (i < width && ends[n - 1 - i] == ends[n - 1 - i + period]) i++;
      if (i == width) break;
    }
    while (count < n && ends[n - 1 - count] == ends[n - 1 - count + period])
      count++;
    if (count > width) {
      width = period;
      hints.period = (uint8_t)period;
    }
  }
  hints.count = count;
  for (uint32_t i = n - width; i < n; i++)
    hints.bits = (hints.bits << 2) | ends[i];
  return hints;
}

static void cache_format_hints(Scanner *s, const unsigned char *ends) {
  s->hints = format_hint_batch(ends, s->hint_remaining);
  s->hint_offset = s->hint_size = 0;
  for (uint32_t n = s->hint_remaining - s->hints.count; n;) {
    FormatHints hints = format_hint_batch(ends, n);
    char record[5 + 1 + 10];
    size_t bytes = (size_t)(write_hint_batch(record, hints, false) - record);
    if (bytes > sizeof(s->hint_cache) - s->hint_size) break;
    memcpy(s->hint_cache + s->hint_size, record, bytes);
    s->hint_size += (uint16_t)bytes;
    n -= hints.count;
  }
}

static bool load_format_hints(Scanner *s, TSLexer *lexer) {
  // Start the trace with a synthetic opening that preserves the inherited scanner state.
  Lookahead in = lookahead_input(lexer);
  const char prefix[] = "<div>";
  in.text = ts_malloc(sizeof(prefix) * sizeof(*in.text));
  if (!in.text) return false;
  in.capacity = sizeof(prefix);
  for (size_t i = 0; prefix[i]; i++) in.text[in.count++] = prefix[i];
  FormatForecast f = {.depth = 1};
  OwnerScan plan = {.forecast = &f, .inherited = s->owners.owner};
  Scanner scan = *s;
  scan.planning = &plan;
  scan.label = (Label){
    .stage = PUSHING,
    .frame = TAG_div,
    .kind = s->hint_template ? KIND_TEMPLATE : KIND_NORMAL
  };
  seek(&in, 0);
  trace_element(&scan, &in);
  bool ok = !plan.failed && !in.failed;
  if (ok) {
    if (
      !f.depth && !f.nested_change && !f.needed && (!f.ordinal || !f.ambiguous)
    )
      s->hint_skip = 1;
    if (lexer->log && f.last_change)
      lexer->log(
        lexer,
        "format_first features:%u, result:%u, correction:%u",
        (unsigned)f.changes[0].features,
        (unsigned)f.changes[0].result,
        (unsigned)f.changes[0].correction
      );
    if (!s->hint_remaining && !s->change_left) ok = cache_format_changes(s, &f);
    if (!s->hint_remaining) s->hint_remaining = (uint32_t)f.needed;
    if (s->hint_remaining > f.end_count) ok = false;
    else cache_format_hints(s, f.ends);
  }
  if (lexer->log)
    lexer->log(
      lexer,
      "format_plan ends:%u, changes:%u, skip:%u, left:%u, kind:%u, ok:%u",
      f.ordinal,
      (unsigned)f.last_change,
      s->change_skip,
      s->change_left,
      (unsigned)s->change_key,
      (unsigned)ok
    );
  free_owner_scan(&plan);
  for (size_t i = 0; i < f.count; i++) {
    ts_free(f.entries[i].attrs.names);
    ts_free(f.entries[i].attrs.text);
  }
  ts_free(f.blocks);
  ts_free(f.frames);
  ts_free(f.heads);
  ts_free(f.entries);
  ts_free(f.ends);
  ts_free(f.changes);
  ts_free(in.text);
  return ok;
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

// Compare attributes while the original source is available. Save only the eviction bit.
static bool plan_format(Scanner *s, TSLexer *lexer) {
  Lookahead input = lookahead_input(lexer);
  FormattingProbe probe = {.tag = (enum Tag)(s->label.frame & 255), .depth = 1};
  for (unsigned id = 1; id < FORMAT_IDS; id++)
    if (
      formatting_tags[id] != probe.tag && open_in_scope(s, formatting_tags[id])
    )
      probe.ancestors |= (uint16_t)(1u << id);
  OwnerScan plan = {.probe = &probe, .inherited = s->owners.owner};
  probe.special_depth = s->end_depth[END_SPECIAL];
  Scanner scan = *s;
  scan.planning = &plan;
  scan.label.prepare_owner = false;
  seek(&input, 0);
  advance(&input.lexer);
  TagName first = {0};
  bool ok = read_label(&input.lexer, &first) &&
    formatting_attributes(&probe.attributes, &input.lexer);
  ts_free(first.overflow);
  seek(&input, 0);
  if (ok) {
    bool complete = trace_element(&scan, &input);
    ok = !input.failed && !plan.failed;
    if (probe.equal == NOAHS_ARK || probe.removal_child) {
      s->removal_child = (uint32_t)probe.removal_child;
      s->label.frame |= UINT64_C(1) << FRAME_BITS;
      s->listed_formats &= (uint16_t)~(1u << formatting_id(probe.tag));
      set_open(
        s,
        probe.tag,
        true,
        probe.removal_child ? 0 : end_scope(s, probe.tag, false)
      );
    } else if (
      complete && !probe.depth && !probe.adoption && no_evictions(&probe)
    )
      s->unchecked_formats = (uint32_t)probe.key_count;
  }
  free_owner_scan(&plan);
  ts_free(probe.keys);
  ts_free(probe.entries);
  ts_free(probe.attributes.names);
  ts_free(probe.attributes.text);
  ts_free(input.text);
  return ok;
}

static bool plan_owners(Scanner *s, TSLexer *lexer) {
  Lookahead input = lookahead_input(lexer);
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
    s->owners.prefix_match |= plan.prefix_match;
    if (lexer->log)
      lexer->log(lexer, "planned %u arbitrary openings", (unsigned)plan.count);
  }
  free_owner_scan(&plan);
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
