#include <assert.h>
#include <stdbool.h>
#include <stdlib.h>

#ifdef TREE_SITTER_REUSE_ALLOCATOR
static bool reject_allocation;
static size_t allocations, requests, fail_request;
static bool allocation_rejected(void) {
  requests++;
  return reject_allocation || (fail_request && requests == fail_request);
}
static void *test_calloc(size_t count, size_t width) {
  if (allocation_rejected()) return NULL;
  void *p = calloc(count, width);
  if (p) allocations++;
  return p;
}
static void *test_realloc(void *old, size_t width) {
  if (allocation_rejected()) return NULL;
  bool fresh = old == NULL;
  void *p = realloc(old, width);
  if (p && fresh) allocations++;
  return p;
}
static void test_free(void *p) {
  if (p) {
    assert(allocations > 0);
    allocations--;
  }
  free(p);
}
static void *test_malloc(size_t width) {
  if (allocation_rejected()) return NULL;
  void *p = malloc(width);
  if (p) allocations++;
  return p;
}
void *(*ts_current_malloc)(size_t) = test_malloc;
void *(*ts_current_calloc)(size_t, size_t) = test_calloc;
void *(*ts_current_realloc)(void *, size_t) = test_realloc;
void (*ts_current_free)(void *) = test_free;
#endif

#include "../src/scanner.c"

typedef struct {
  TSLexer lexer;
  const char *p, *end;
} Input;

static bool mock_eof(const TSLexer *lexer) {
  return !*((const Input *)lexer)->p;
}
static void mock_advance(TSLexer *lexer, bool skip) {
  (void)skip;
  Input *input = (Input *)lexer;
  assert(*input->p);
  lexer->lookahead = *++input->p;
}

static void mock_mark_end(TSLexer *lexer) {
  Input *input = (Input *)lexer;
  input->end = input->p;
}

static Input source(const char *text) {
  return (
    Input
  ){.p = text,
    .lexer = {
      .lookahead = *text,
      .advance = mock_advance,
      .eof = mock_eof,
      .mark_end = mock_mark_end
    }};
}

static void round_trip(Scanner *s) {
  char buffer[TREE_SITTER_SERIALIZATION_BUFFER_SIZE + 1] = {0};
  char second[TREE_SITTER_SERIALIZATION_BUFFER_SIZE] = {0};
  buffer[sizeof(second)] = 42;
  unsigned n = tree_sitter_html_external_scanner_serialize(s, buffer);
  assert(n <= sizeof(second) && buffer[sizeof(second)] == 42);
  Scanner restored = {0};
  tree_sitter_html_external_scanner_deserialize(&restored, buffer, n);
  assert(n == tree_sitter_html_external_scanner_serialize(&restored, second));
  assert(!memcmp(buffer, second, n));
  *s = restored;
}

static void reference_and_tag_boundaries(void) {
  Scanner s = {0};
  const char *ref = "&#x0041;";
  Input input = source(ref);
  const bool data[TOKEN_COUNT] = {[DATA_REFERENCE] = true};
  assert(scan_token(&s, &input.lexer, data));
  assert(input.lexer.result_symbol == DATA_REFERENCE && input.end == ref);
  assert(input.p == ref + 7);
  round_trip(&s);
  input = source(ref + 3);
  const bool digits[TOKEN_COUNT] = {[REF_DIGITS] = true};
  assert(scan_token(&s, &input.lexer, digits));
  assert(input.lexer.result_symbol == REF_DIGITS && input.end == ref + 7);

  const char *close = "/>x";
  input = source(close);
  const bool foreign[TOKEN_COUNT] = {[FOREIGN_SOLIDUS] = true};
  assert(scan_solidus(&s, &input.lexer, foreign));
  assert(
    input.lexer.result_symbol == FOREIGN_SOLIDUS && input.end == close + 1
  );
  input = source(close);
  const bool end[TOKEN_COUNT] = {[END_SOLIDUS] = true};
  assert(scan_solidus(&s, &input.lexer, end));
  assert(input.lexer.result_symbol == END_SOLIDUS && input.end == close + 1);
}

static bool ancestor_closing_plan(void) {
  Input input = source("<x-a><x-b></x-q></X-A></x-b>");
  Scanner s = {.owners.depth = 1};
  if (!next_owner(&s, &input.lexer)) return false;
  assert(s.owners.owner == 5);
  round_trip(&s);
  assert(next_owner(&s, &input.lexer) && s.owners.owner == 4);
  return true;
}

static bool long_names(void) {
  Input input = source(
    "<x-abcdefghijklmnopqrstuvwxyz0123456789-a><x-abcdefghijklmnopqrstuvwxyz0123456789-b></X-abcdefghijklmnopqrstuvwxyz0123456789-A>"
  );
  Scanner s = {.owners.depth = 1};
  if (!next_owner(&s, &input.lexer)) return false;
  assert(s.owners.owner == 3);
  assert(next_owner(&s, &input.lexer) && s.owners.owner == 2);
  return true;
}

static void saved_names(void) {
  uint8_t a[] = "x-a", b[] = "x-b";
  TagName first = {.tag = TAG_other, .label = {.bytes = a, .size = 3}};
  TagName second = {.tag = TAG_other, .label = {.bytes = b, .size = 3}};
  Scanner s = {0};
  for (unsigned i = 0; i <= UINT8_MAX; i++) assert(save_name(&s, &first.label));
  assert(save_name(&s, &second.label));
  round_trip(&s);
  assert(saved_match(&s, &first, false) == OUTER_NAME);
  assert(saved_match(&s, &second, false) == INNER_NAME);
  pop_name(&s);
  assert(saved_match(&s, &second, false) == NO_MATCH);
  for (unsigned i = 0; i <= UINT8_MAX; i++) {
    assert(saved_match(&s, &first, false) == INNER_NAME);
    pop_name(&s);
  }
  assert(!s.name_bytes);
  assert(!tree_sitter_html_external_scanner_serialize(&s, NULL));
}

static bool duplicate_attributes(void) {
  Input input = source(" id=a title='ID' ID=b />");
  Scanner s = {0};
  if (!plan_duplicates(&s, &input.lexer, true)) return false;
  round_trip(&s);
  assert(s.remaining == 3 && !s.base && s.duplicate[0] == 4);
  return true;
}

static void cached_closings(void) {
  const uint32_t ends[] =
    {UINT32_MAX, 1, 3, 5, 7, 6, 5, 4, 0, 0, 0, UINT32_MAX};
  Scanner s = {.owners.depth = 1};
  cache_ends(&s, ends, sizeof(ends) / sizeof(*ends));
  for (size_t i = 0; i < sizeof(ends) / sizeof(*ends); i++) {
    round_trip(&s);
    assert(next_owner(&s, NULL) && s.owners.owner == ends[i]);
  }
  assert(!s.owners.repeat && !s.owners.size);
}

static void recovered_states(void) {
  Input input = source("x>");
  Scanner s = {.owners.depth = 1};
  assert(!next_owner(&s, &input.lexer));
  assert(!s.owners.size && !s.owners.repeat);
  s = (Scanner){.remaining = WINDOW_BITS + 1, .base = WINDOW_BITS + 1};
  assert(!next_plan(&s, &input.lexer));
  s = (Scanner){
    .current = {.tag = TAG_other},
    .frame = save_context((Context){.tag = UINT8_MAX}, false) << 1
  };
  assert(restore_parent(&s, &input.lexer));
  assert(!s.name_bytes && s.current.tag < TAG_COUNT);
}

static void full_state(void) {
  Context c = {
    .tag = TAG_tbody,
    .space = HTML,
    .cells = true,
    .before = ROW_GROUP | ROW | CELL,
    .optional_end = true
  };
  Scanner s = {
    .current = c,
    .frame = save_context(c, true),
    .owners = {.size = OWNER_BYTES, .closing = UINT32_MAX},
    .remaining = WINDOW_BITS
  };
  uint8_t bytes[NAME_BYTES - 2];
  memset(bytes, 'x', sizeof(bytes));
  Label full = {.bytes = bytes, .size = sizeof(bytes)};
  assert(save_name(&s, &full));
  assert(s.name_bytes == NAME_BYTES);
  assert(!save_name(&s, &(Label){.bytes = bytes, .size = 1}));
  s.owners.depth = 1;
  memset(s.duplicate, 0xff, sizeof(s.duplicate));
  memset(s.owner_cache, 0xff, sizeof(s.owner_cache));
  round_trip(&s);
  Context restored = restore_context(s.frame);
  assert(
    restored.before == c.before &&
    restored.tag == TAG_tbody &&
    restored.cells &&
    restored.optional_end
  );
  assert(s.name_bytes == NAME_BYTES && !memcmp(s.names, bytes, sizeof(bytes)));
  assert(s.owners.closing == UINT32_MAX && s.owners.size == OWNER_BYTES);
  assert(
    s.duplicate[WINDOW_BYTES - 1] == 255 &&
    s.owner_cache[OWNER_BYTES - 1] == (char)0xff
  );
  tree_sitter_html_external_scanner_deserialize(&s, NULL, 0);
  assert(!tree_sitter_html_external_scanner_serialize(&s, NULL));
}
#ifdef TREE_SITTER_REUSE_ALLOCATOR
static void failed_growth_keeps_the_existing_allocation(void) {
  size_t capacity = 0;
  void *p = grow(NULL, &capacity, sizeof(Name));
  assert(p && capacity >= 1);
  size_t old = capacity;
  reject_allocation = true;
  assert(!grow(p, &capacity, sizeof(Name)) && capacity == old);
  assert(!tree_sitter_html_external_scanner_create());
  reject_allocation = false;
  ts_free(p);
  tree_sitter_html_external_scanner_destroy(
    tree_sitter_html_external_scanner_create()
  );
  assert(allocations == 0);
}

static void test_allocations(bool (*check)(void)) {
  requests = 0;
  assert(check());
  assert(!allocations);
  size_t total = requests;
  for (fail_request = 1; fail_request <= total; fail_request++) {
    requests = 0;
    assert(!check());
    assert(!allocations);
  }
  fail_request = 0;
}
#else
static void test_allocations(bool (*check)(void)) {
  assert(check());
}
#endif
int main(void) {
  reference_and_tag_boundaries();
  test_allocations(ancestor_closing_plan);
  test_allocations(long_names);
  test_allocations(duplicate_attributes);
  full_state();
  saved_names();
  cached_closings();
  recovered_states();
#ifdef TREE_SITTER_REUSE_ALLOCATOR
  failed_growth_keeps_the_existing_allocation();
#endif
  return 0;
}
