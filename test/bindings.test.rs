use konomanoasa_tree_sitter_html as html;
use tree_sitter::{Parser, Query, QueryCursor, StreamingIterator};

#[test]
fn parses_html_and_captures_written_tag_names() {
  let source = "<!doctype html><p>text</p>";
  let language = html::LANGUAGE.into();
  let mut parser = Parser::new();
  parser.set_language(&language).unwrap();
  let tree = parser.parse(source, None).unwrap();
  assert_eq!(tree.root_node().kind(), "document");
  assert!(!tree.root_node().has_error());
  assert!(html::NODE_TYPES.contains("\"syntax_issue\""));
  let query = Query::new(&language, html::HIGHLIGHTS_QUERY).unwrap();
  let mut cursor = QueryCursor::new();
  let mut captures =
    cursor.captures(&query, tree.root_node(), source.as_bytes());
  let mut tags = Vec::new();
  while let Some((matched, index)) = captures.next() {
    let capture = matched.captures()[*index];
    if query.capture_names()[capture.index as usize] == "tag" {
      tags.push(capture.node.utf8_text(source.as_bytes()).unwrap());
    }
  }
  assert_eq!(tags, ["p", "p"]);
}
