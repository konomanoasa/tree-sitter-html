import html from "@konomanoasa/tree-sitter-html";
import Parser from "tree-sitter";

export function createParser() {
  const parser = new Parser();
  parser.setLanguage(html);
  return parser;
}
