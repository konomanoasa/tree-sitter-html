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
    restored.start_name_issue == input->start_name_issue &&
    restored.script == input->script &&
    restored.template_mode == input->template_mode &&
    restored.name_prefix == input->name_prefix &&
    restored.pending_token == input->pending_token &&
    restored.ignore_select == input->ignore_select &&
    restored.frameset_root == input->frameset_root &&
    restored.form_pointer == input->form_pointer &&
    restored.detached_form == input->detached_form &&
    restored.form_level == input->form_level &&
    restored.form_floor == input->form_floor &&
    restored.foreign_level == input->foreign_level &&
    restored.foreign_floor == input->foreign_floor &&
    !memcmp(
      restored.form_names,
      input->form_names,
      sizeof(input->form_names)
    ) &&
    restored.tail_allows_html == input->tail_allows_html &&
    restored.body_ended == input->body_ended &&
    restored.tail_closes_html == input->tail_closes_html &&
    restored.html_start == input->html_start &&
    restored.resume_tag == input->resume_tag &&
    restored.frameset_disallowed == input->frameset_disallowed &&
    restored.non_quirks == input->non_quirks &&
    restored.plaintext == input->plaintext
  );
  assert(memcmp(restored.open, input->open, sizeof(input->open)) == 0);
  assert(memcmp(restored.foreign, input->foreign, sizeof(input->foreign)) == 0);
  assert(memcmp(restored.present, input->present, sizeof(input->present)) == 0);
  assert(
    restored.region == input->region &&
    restored.html_end == input->html_end &&
    restored.prefix_format == input->prefix_format
  );
  assert(
    restored.format_order == input->format_order &&
    restored.format_context == input->format_context
  );
  assert(restored.unchecked_formats == input->unchecked_formats);
  assert(restored.listed_formats == input->listed_formats);
  assert(restored.removal_child == input->removal_child);
  if (restored.marker_ends) {
    assert(restored.marker_ends == input->marker_ends);
    assert(restored.starts_after_clear == input->starts_after_clear);
  }
  assert(restored.hint_size <= input->hint_size - input->hint_offset);
  assert(!memcmp(
    restored.hint_cache,
    input->hint_cache + input->hint_offset,
    restored.hint_size
  ));
  assert(
    restored.hint_skip == input->hint_skip &&
    restored.change_left == input->change_left &&
    restored.change_order.names == input->change_order.names &&
    restored.change_order.open == input->change_order.open &&
    restored.change_key == input->change_key &&
    restored.change_width == input->change_width &&
    restored.change_phase == input->change_phase &&
    restored.change_names == input->change_names &&
    restored.change_features == input->change_features &&
    restored.change_rebuilt == input->change_rebuilt &&
    restored.change_cycle == input->change_cycle &&
    !memcmp(
      restored.change_pattern,
      input->change_pattern,
      change_bytes(input)
    ) &&
    restored.change_period == input->change_period &&
    restored.change_index == input->change_index &&
    restored.change_skip == input->change_skip &&
    restored.hint_remaining == input->hint_remaining &&
    restored.hints.count == input->hints.count &&
    restored.hints.period == input->hints.period &&
    restored.hint_template == input->hint_template &&
    restored.hints.bits == input->hints.bits
  );
  assert(
    restored.displaced_names == input->displaced_names &&
    restored.reconstructed == input->reconstructed &&
    !memcmp(restored.displaced, input->displaced, sizeof(input->displaced))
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
    !memcmp(
      restored.label.form_words,
      input->label.form_words,
      sizeof(input->label.form_words)
    ) &&
    restored.label.form_word == input->label.form_word &&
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
    restored.owners.prefix_match == input->owners.prefix_match &&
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
  for (unsigned i = 1; i < 15; i++) {
    s.displaced[i] = UINT32_MAX;
    s.displaced_names |= (uint16_t)(1u << i);
  }
  s.reconstructed = 0x5554;
  s.format_order = UINT64_C(0xedcba987654321);
  s.format_context = format_lanes(s.reconstructed);
  s.hint_skip = UINT32_MAX;
  s.change_skip = UINT32_MAX;
  s.change_left = UINT32_MAX;
  s.change_period = 32;
  s.change_index = 31;
  memset(s.change_pattern, 255, 8);
  s.unchecked_formats = UINT32_MAX;
  round_trip(&s);
  s.scope = SCOPE_MASK;
  s.start_name_issue = RUBY_NAME;
  s.ignore_select = true;
  s.frameset_root = true;
  s.owners = (Owners){
    .owner = UINT32_MAX,
    .prefix_match = true,
    .closing = UINT32_MAX,
    .previous = UINT32_MAX,
    .step = UINT32_MAX,
    .repeat = UINT32_MAX,
    .size = OWNER_BYTES
  };
  memset(s.owner_cache, 2, OWNER_BYTES);
  s.form_pointer = true;
  s.detached_form = true;
  s.form_level = UINT32_MAX;
  s.form_floor = UINT32_MAX - 1;
  s.foreign_level = UINT32_MAX;
  s.foreign_floor = UINT32_MAX - 1;
  for (unsigned i = 0; i < TAG_other; i++)
    s.form_names[i / 64] |= UINT64_C(1) << (i % 64);
  s.tail_allows_html = true;
  s.resume_tag = 2;
  s.frameset_disallowed = true;
  s.plaintext = true;
  s.non_quirks = true;
  s.script = 2;
  s.template_mode = TEMPLATE_GROUP;
  s.name_prefix = CAN_MATCH_END;
  s.pending_token = TABLE_ELEMENT;
  s.arbitrary_depth = UINT32_MAX;
  for (unsigned i = 0; i < END_ANY; i++) s.end_depth[i] = UINT32_MAX;
  for (unsigned i = 0; i < TAG_other; i++) {
    if (tags[i].kind != VOID && tags[i].kind != FOREIGN)
      s.open[i] = end_scope(&s, (enum Tag)i, false);
    set_open(&s, (enum Tag)i, false, i + 1);
  }
  s.open[TAG_b] = FORMAT_ENDED;
  s.prefix_format = (uint8_t)formatting_id(TAG_b);
  s.region = new_foreign_region(&s);
  assert(s.region == TAG_COUNT);
  s.html_end = TAG_template + 1;
  round_trip(&s);
  s.hint_remaining = UINT32_MAX - 1;
  s.hints.count = UINT32_MAX - 9;
  s.hints.period = HINT_BATCH;
  s.hint_size = sizeof(s.hint_cache);
  s.marker_ends = UINT16_MAX;
  s.starts_after_clear = UINT16_MAX - 1;
  s.hint_template = true;
  s.hints.bits = UINT64_MAX;
  round_trip(&s);
  s.hint_remaining = s.hints.count = 0;
  s.hint_size = 0;
  s.hint_template = false;
  s.hints = (FormatHints){0};
  s.label = (Label){
    .frame = UINT64_MAX,
    .form_word = FORM_WORDS,
    .stage = POPPING,
    .scope_digit = RESTORE_6 - RESTORE_0 + 1,
    .end_id = TAG_other,
    .save = SCOPE_MASK,
    .prepare_owner = true,
    .matches_other = true,
    .fallback = MISSING_END,
    .following_start = TAG_tbody + 1
  };
  for (unsigned i = 0; i < FORM_WORDS; i++) s.label.form_words[i] = UINT64_MAX;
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
  s.change_key = CHANGE_CHOICES;
  s.change_features = 2 * REBUILT_BIT - 1;
  s.change_width = 1;
  s.change_period = s.change_cycle =
    (uint16_t)(8 * (sizeof(s.change_pattern) - choice_table_bytes(&s)));
  s.change_index = s.change_cycle - 1;
  s.change_names = UINT16_MAX;
  s.change_rebuilt = true;
  memset(s.change_pattern, 0x88, sizeof(s.change_pattern));
  memset(s.change_pattern, 0x44, choice_table_bytes(&s) / 2);
  fit_format_changes(&s);
  assert(
    s.change_features < 2 * REBUILT_BIT - 1 &&
    !s.change_period &&
    !s.change_cycle
  );
  assert(s.change_left == UINT32_MAX && slot_mask(s.change_pattern, 0) == 12);
  round_trip(&s);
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

static void keep_position(TSLexer *lexer) {
  (void)lexer;
}

static void marker_suffix_checks_require_a_possible_formatting_end(void) {
  Scanner s = {0};
  Input input = {
    .p = "<b><b></object><i>",
    .lexer = {.lookahead = '<', .advance = input_advance, .eof = input_eof}
  };
  assert(!scan_format_suffix(&s, &input.lexer, TAG_object, true));
  assert(s.marker_ends == 1);
  assert(s.starts_after_clear == 1u << formatting_id(TAG_i));

  s = (Scanner){0};
  const char *suffix = "<b><b></object><i></b>";
  input.p = suffix;
  input.lexer.lookahead = '<';
  assert(scan_format_suffix(&s, &input.lexer, TAG_object, true));
  assert(input_eof(&input.lexer));
  assert(s.marker_ends == (1u | (1u << formatting_id(TAG_b))));
  input.p = suffix;
  input.lexer.lookahead = '<';
  assert(scan_format_suffix(&s, &input.lexer, TAG_object, true));
  assert(input.p <= suffix + sizeof("<b>") - 1);
}

static void
saved_format_hints_emit_mixed_and_repeating_ends_without_rereading(void) {
  enum { MIXED = HINT_BATCH + 3, REPEATED = 8 * HINT_BATCH + 1 };
  unsigned char ends[MIXED + REPEATED];
  const unsigned char cycle[] = {2, 1, 3};
  for (unsigned i = 0; i < MIXED; i++)
    ends[i] = (unsigned char)((i / 5 + i % 3) % 4);
  for (unsigned i = 0; i < REPEATED; i++)
    ends[MIXED + i] = cycle[i % sizeof(cycle)];
  Scanner s =
    {.hint_remaining = sizeof(ends), .marker_ends = 5, .starts_after_clear = 2};
  cache_format_hints(&s, ends);
  assert(
    s.hints.count >= REPEATED && s.hints.period == sizeof(cycle) && s.hint_size
  );
  bool valid[TOKEN_COUNT] = {[FORMAT_READY] = true};
  Input input = {
    .p = "",
    .lexer =
      {.eof = input_eof, .advance = input_advance, .mark_end = keep_position}
  };
  for (size_t i = sizeof(ends); i; i--) {
    char buffer[TREE_SITTER_SERIALIZATION_BUFFER_SIZE];
    unsigned size = tree_sitter_html_external_scanner_serialize(&s, buffer);
    tree_sitter_html_external_scanner_deserialize(&s, buffer, size);
    assert(s.marker_ends == 5 && s.starts_after_clear == 2);
    assert(scan_token(&s, &input.lexer, valid));
    assert(input.lexer.result_symbol == HINT_ACCEPTED + ends[i - 1]);
  }
  assert(
    scan_token(&s, &input.lexer, valid) &&
    input.lexer.result_symbol == FORMAT_READY
  );
}

static void absolute_format_results_survive_a_changed_displaced_context(void) {
  enum { GROUPS = 1400 };
  unsigned i = formatting_id(TAG_i), b = formatting_id(TAG_b);
  FormatDecision *changes = calloc(4 * GROUPS, sizeof(*changes));
  assert(changes);
  uint32_t seed = 7;
  for (unsigned n = 0; n < GROUPS; n++) {
    seed = (uint32_t)((uint64_t)seed * 48271 % 2147483647);
    uint8_t last = seed % 2 ? 1 : 3;
    changes[4 * n] =
      (FormatDecision){.features = 48 + i, .result = 2, .correction = 2};
    changes[4 * n + 1] =
      (FormatDecision){.features = 48 + b, .result = 3, .correction = 3};
    changes[4 * n + 2] = (FormatDecision){
      .features = 48 + b,
      .result = last,
      .correction = last == 1 ? 0 : last
    };
    changes[4 * n + 3] =
      (FormatDecision){.features = formatting_id(TAG_em), .result = 3};
  }
  FormatForecast forecast = {.changes = changes, .last_change = 4 * GROUPS};
  Scanner s = {0};
  assert(cache_format_changes(&s, &forecast));
  free(changes);
  assert(s.change_left == 4 * GROUPS);
  assert(s.change_names & (1u << formatting_id(TAG_em)));
  assert(s.change_key == CHANGE_CHOICES);
  s.displaced_names = (uint16_t)(1u << i);
  s.displaced[i] = 1;
  char buffer[TREE_SITTER_SERIALIZATION_BUFFER_SIZE];
  unsigned size = tree_sitter_html_external_scanner_serialize(&s, buffer);
  tree_sitter_html_external_scanner_deserialize(&s, buffer, size);
  assert(next_format_result(&s, NULL, TAG_i, STRAY_END) == NESTED_ELEMENT);
}

static void missing_format_ranks_keep_only_unanimous_results(void) {
  unsigned id = formatting_id(TAG_b);
  Scanner choices = {
    .change_key = CHANGE_CHOICES,
    .change_names = UINT64_C(1) << id,
    .change_left = 4,
    .change_width = 4,
    .change_period = 1,
    .change_pattern = {0xce, 0x49, 1}
  };
  round_trip(&choices);
  assert(
    next_format_result(&choices, NULL, TAG_b, STRAY_END) == NESTED_ELEMENT
  );
  assert(
    next_format_result(&choices, NULL, TAG_b, STRAY_END) == RECONSTRUCTED_END
  );
  assert(next_format_result(&choices, NULL, TAG_b, STRAY_END) == STRAY_END);
  assert(
    next_format_result(&choices, NULL, TAG_b, STRAY_END) == NESTED_ELEMENT
  );
  assert(!choices.change_left);
  assert(next_format_result(&choices, NULL, TAG_b, STRAY_END) == STRAY_END);
  round_trip(&choices);
}

static void retained_format_ranks_repeat_after_an_unknown_suffix(void) {
  unsigned b = formatting_id(TAG_b), i = formatting_id(TAG_i);
  Scanner s = {
    .change_key = CHANGE_CHOICES,
    .change_names = (UINT64_C(1) << b) | (UINT64_C(1) << i),
    .change_features = 1,
    .change_left = 4,
    .change_width = 1,
    .change_period = 1,
    .change_pattern = {0x5a, 1},
    .change_cycle = 3,
    .change_index = 1
  };
  assert(!(b & 1) && (i & 1));
  assert(
    next_format_result(&s, NULL, TAG_em, STRAY_END) == STRAY_END &&
    s.change_left == 4
  );
  assert(next_format_result(&s, NULL, TAG_b, STRAY_END) == RECONSTRUCTED_END);
  round_trip(&s);
  assert(
    next_format_result(&s, NULL, TAG_i, NESTED_ELEMENT) == NESTED_ELEMENT &&
    !s.change_index
  );
  assert(next_format_result(&s, NULL, TAG_b, STRAY_END) == STRAY_END);
  assert(
    next_format_result(&s, NULL, TAG_i, RECONSTRUCTED_END) == RECONSTRUCTED_END
  );
  round_trip(&s);
}

int main(void) {
  saved_format_hints_emit_mixed_and_repeating_ends_without_rereading();
  marker_suffix_checks_require_a_possible_formatting_end();
  missing_format_ranks_keep_only_unanimous_results();
  absolute_format_results_survive_a_changed_displaced_context();
  retained_format_ranks_repeat_after_an_unknown_suffix();
  round_trip(&(Scanner){
    .change_left = UINT32_MAX,
    .change_skip = UINT32_MAX,
    .change_order = {.names = UINT64_C(0x123456789abcde12), .open = UINT32_MAX}
  });
  round_trip(&(
    Scanner
  ){.change_left = UINT32_MAX,
    .change_skip = UINT32_MAX,
    .change_key = CHANGE_NAME,
    .change_index = 2,
    .change_period = 3,
    .change_pattern = {36, 62, 90, 5, 126, 14, 35, 13, 8, 4, 71, 88}});
  Scanner choices = {
    .change_left = 5,
    .change_period = 8 * (TREE_SITTER_SERIALIZATION_BUFFER_SIZE - 2),
    .change_index = 8 * (TREE_SITTER_SERIALIZATION_BUFFER_SIZE - 2) - 5,
    .change_key = CHANGE_CHOICES,
    .change_phase = 2,
    .change_width = 3,
    .change_pattern = {0x35, 7},
    .change_names = UINT16_MAX
  };
  choices.change_pattern[sizeof(choices.change_pattern) - 1] = 0xb8;
  fit_format_changes(&choices);
  assert(choices.change_period == 5 && !choices.change_index);
  assert(choices.change_pattern[2] == 0x17);
  round_trip(&choices);

  Scanner detached = {.listed_formats = (uint16_t)(1u << formatting_id(TAG_i))};
  set_open(&detached, TAG_b, true, FORMAT_ENDED + 4);
  set_open(&detached, TAG_i, true, end_scope(&detached, TAG_i, false));
  round_trip(&detached);
  detached.removal_child = UINT32_MAX;
  round_trip(&detached);
  round_trip(&(Scanner){.body_ended = true});
  round_trip(&(Scanner){.tail_closes_html = true});
  round_trip(&(Scanner){.html_start = true});
  round_trip(&(Scanner){.hint_skip = UINT32_MAX});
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
