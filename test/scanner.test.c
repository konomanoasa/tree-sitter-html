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
  const char *p;
} Input;

static bool input_eof(const TSLexer *lexer) {
  return !*((const Input *)lexer)->p;
}
static void input_advance(TSLexer *lexer, bool skip) {
  (void)skip;
  Input *input = (Input *)lexer;
  assert(*input->p);
  lexer->lookahead = *++input->p;
}
static bool ancestor_closing_plan(void) {
  const char *text = "<x-a><x-b></x-q></X-A></x-b>";
  Input input = {
    .p = text,
    .lexer = {.lookahead = '<', .advance = input_advance, .eof = input_eof}
  };
  Scanner s = {
    .label = {.stage = PUSHING, .frame = TAG_other, .kind = KIND_NORMAL}
  };
  s.arbitrary_depth = 1;
  s.end_depth[END_FOREIGN] = 1;
  if (!next_owner(&s, &input.lexer)) return false;
  assert(s.owners.owner == 5);
  assert(next_owner(&s, &input.lexer) && s.owners.owner == 4);
  return true;
}

static void saved_runs_stop_before_partial_records(void) {
  const char cache[] = {2, (char)0x83, 1, (char)0x80, 1, 6};
  const unsigned expected[] = {0, 1, 1, 1, 1, 5, 6};
  for (unsigned room = 0; room <= sizeof(cache); room++)
    assert(complete_runs(cache, room) == expected[room]);
}

static void round_trip(const Scanner *input) {
  char buffer[TREE_SITTER_SERIALIZATION_BUFFER_SIZE + 1] = {0};
  char second[TREE_SITTER_SERIALIZATION_BUFFER_SIZE] = {0};
  Scanner saved = *input, restored = {0};
  buffer[sizeof(buffer) - 1] = 42;
  unsigned n = tree_sitter_html_external_scanner_serialize(&saved, buffer);
  assert(n <= sizeof(second) && buffer[sizeof(buffer) - 1] == 42);
  tree_sitter_html_external_scanner_deserialize(&restored, buffer, n);
  assert(
    restored.scope == input->scope &&
    restored.script == input->script &&
    restored.template_mode == input->template_mode &&
    restored.ignore_select == input->ignore_select &&
    restored.frameset_root == input->frameset_root &&
    restored.form_pointer == input->form_pointer &&
    restored.frameset_disallowed == input->frameset_disallowed
  );
  assert(memcmp(restored.open, input->open, sizeof(input->open)) == 0);
  assert(memcmp(restored.foreign, input->foreign, sizeof(input->foreign)) == 0);
  assert(memcmp(restored.present, input->present, sizeof(input->present)) == 0);
  assert(
    restored.region == input->region && restored.html_end == input->html_end
  );
  assert(restored.arbitrary_depth == input->arbitrary_depth);
  assert(
    memcmp(restored.end_depth, input->end_depth, sizeof(input->end_depth)) == 0
  );
  assert(
    restored.label.stage == input->label.stage &&
    restored.label.kind == input->label.kind
  );
  assert(
    restored.label.frame == input->label.frame &&
    restored.label.fallback == input->label.fallback &&
    restored.label.following_start == input->label.following_start
  );
  assert(
    restored.label.save == input->label.save &&
    restored.label.end_id == input->label.end_id &&
    restored.label.matches_other == input->label.matches_other &&
    restored.label.prepare_owner == input->label.prepare_owner &&
    restored.label.scope_digit == input->label.scope_digit
  );
  assert(
    restored.owners.closing == input->owners.closing &&
    restored.owners.owner == input->owners.owner &&
    restored.owners.previous == input->owners.previous &&
    restored.owners.step == input->owners.step &&
    restored.owners.repeat == input->owners.repeat
  );
  unsigned size = input->owners.size - input->owners.offset;
  assert(restored.owners.size <= size && restored.owners.offset == 0);
  assert(
    restored.owners.size == size || n == TREE_SITTER_SERIALIZATION_BUFFER_SIZE
  );
  assert(!memcmp(
    restored.owner_cache,
    input->owner_cache + input->owners.offset,
    restored.owners.size
  ));
  assert(restored.name_active == input->name_active);
  if (input->name_active)
    assert(restored.name_remaining == input->name_remaining);
  assert(restored.span_token == input->span_token);
  if (input->span_token)
    assert(
      restored.span_length == input->span_length &&
      restored.following_token == input->following_token &&
      restored.following_length == input->following_length
    );
  if (input->remaining) {
    assert(
      restored.base == input->base && restored.remaining == input->remaining
    );
    assert(!memcmp(
      restored.duplicate,
      input->duplicate,
      (input->remaining - input->base + 7) / 8
    ));
  }
  assert(tree_sitter_html_external_scanner_serialize(&restored, second) == n);
  assert(memcmp(buffer, second, n) == 0);
}

static void serialized_state_fits_in_every_lexical_phase(void) {
  Scanner s = {0};
  round_trip(&s);
  s.scope = UINT16_MAX;
  s.ignore_select = true;
  s.frameset_root = true;
  s.owners = (Owners){
    .owner = UINT32_MAX,
    .closing = UINT32_MAX,
    .previous = UINT32_MAX,
    .step = UINT32_MAX,
    .repeat = UINT32_MAX,
    .size = OWNER_BYTES
  };
  memset(s.owner_cache, 2, OWNER_BYTES);
  s.form_pointer = true;
  s.frameset_disallowed = true;
  s.script = 2;
  s.template_mode = TEMPLATE_GROUP;
  s.arbitrary_depth = UINT32_MAX;
  for (unsigned i = 0; i < END_ANY; i++) s.end_depth[i] = UINT32_MAX;
  for (unsigned i = 0; i < TAG_other; i++) {
    if (tags[i].kind != VOID && tags[i].kind != FOREIGN)
      s.open[i] = end_scope(&s, (enum Tag)i, false);
    set_open(&s, (enum Tag)i, false, i + 1);
  }
  s.region = new_foreign_region(&s);
  assert(s.region == TAG_COUNT);
  s.html_end = TAG_template + 1;
  round_trip(&s);
  s.label = (Label){
    .frame = UINT64_MAX,
    .stage = POPPING,
    .scope_digit = 3,
    .end_id = TAG_other,
    .save = 127,
    .prepare_owner = true,
    .matches_other = true,
    .fallback = MISSING_END,
    .following_start = TAG_tbody + 1
  };
  for (s.owners.offset = 0; s.owners.offset <= OWNER_BYTES; s.owners.offset++)
    round_trip(&s);
  s.owners.offset = 0;
  s.label = (Label){0};
  s.name_remaining = UINT32_MAX;
  for (s.name_active = 1; s.name_active <= 4; s.name_active++) round_trip(&s);
  s.name_active = 0;
  s.span_token = COMMENT_CONTENT;
  s.span_length = UINT32_MAX;
  s.following_token = COMMENT_END;
  s.following_length = 3;
  round_trip(&s);
  s.span_token = 0;
  s.base = UINT32_MAX - WINDOW_BITS;
  memset(s.duplicate, 165, sizeof(s.duplicate));
  for (unsigned i = 0; i <= WINDOW_BITS; i++) {
    s.remaining = s.base + i;
    round_trip(&s);
  }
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

#endif

int main(void) {
  serialized_state_fits_in_every_lexical_phase();
  assert(ancestor_closing_plan());
#ifdef TREE_SITTER_REUSE_ALLOCATOR
  size_t total = requests;
  for (fail_request = 1; fail_request <= total; fail_request++) {
    requests = 0;
    ancestor_closing_plan();
    assert(allocations == 0);
  }
  fail_request = 0;
#endif
  saved_runs_stop_before_partial_records();
#ifdef TREE_SITTER_REUSE_ALLOCATOR
  failed_growth_keeps_the_existing_allocation();
#endif
  return 0;
}
