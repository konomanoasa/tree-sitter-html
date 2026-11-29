import unittest
from importlib.resources import files
from types import CapsuleType

import tree_sitter_html

from tree_sitter import Language, Parser, Query, QueryCursor


class BindingsTest(unittest.TestCase):
    def test_packaged_language_and_query_capture_written_html_tags(self):
        capsule = tree_sitter_html.language()
        self.assertIsInstance(capsule, CapsuleType)
        language = Language(capsule)
        self.assertEqual(language.name, "html")
        source = b"<!doctype html><p>text</p>"
        tree = Parser(language).parse(source)
        self.assertEqual(tree.root_node.type, "document")
        self.assertFalse(tree.root_node.has_error)
        query = Query(language, tree_sitter_html.HIGHLIGHTS_QUERY)
        tags = QueryCursor(query).captures(tree.root_node)["tag"]
        self.assertEqual(sorted(node.start_byte for node in tags), [16, 24])
        package = files(tree_sitter_html)
        self.assertTrue(package.joinpath("py.typed").is_file())
        self.assertTrue(package.joinpath("binding.pyi").is_file())


if __name__ == "__main__":
    unittest.main()
