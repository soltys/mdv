; mdv's highlights for ```markdown blocks: the block structure. Inline
; text (emphasis, code spans, links) comes from markdown_inline.scm,
; which highlight.c runs on every (inline) node and table cell.

(atx_heading (inline) @markup.heading)
(atx_heading
  [(atx_h1_marker) (atx_h2_marker) (atx_h3_marker)
   (atx_h4_marker) (atx_h5_marker) (atx_h6_marker)] @markup.heading.marker)
(setext_heading (paragraph) @markup.heading)
[(setext_h1_underline) (setext_h2_underline)] @markup.heading.marker

[(list_marker_plus) (list_marker_minus) (list_marker_star)
 (list_marker_dot) (list_marker_parenthesis)] @markup.list
[(task_list_marker_checked) (task_list_marker_unchecked)] @markup.list.checked
(thematic_break) @punctuation.special

(block_quote) @markup.quote
(block_quote_marker) @punctuation.special
(block_continuation) @punctuation.special

(fenced_code_block) @markup.raw.block
(indented_code_block) @markup.raw.block
(fenced_code_block_delimiter) @punctuation.delimiter
(info_string) @label

(link_reference_definition (link_label) @markup.link.label)
(link_destination) @markup.link.url
(link_title) @string

(pipe_table_header) @markup.heading.table
[(pipe_table_delimiter_row) "|"] @punctuation.special

(html_block) @markup.html
(minus_metadata) @comment
(plus_metadata) @comment
(backslash_escape) @string.escape
