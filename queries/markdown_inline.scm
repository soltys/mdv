; mdv's highlights for inline Markdown inside ```markdown blocks.

(emphasis) @markup.italic
(strong_emphasis) @markup.strong
(strikethrough) @markup.strikethrough
(code_span) @markup.raw
(latex_block) @markup.math

[(emphasis_delimiter) (code_span_delimiter) (latex_span_delimiter)] @punctuation.delimiter

(link_text) @markup.link.label
(image_description) @markup.link.label
(link_label) @markup.link.label
(link_destination) @markup.link.url
(link_title) @string
[(uri_autolink) (email_autolink)] @markup.link.url

(inline_link ["[" "]" "(" ")"] @punctuation.delimiter)
(image ["!" "[" "]" "(" ")"] @punctuation.delimiter)
(full_reference_link ["[" "]"] @punctuation.delimiter)
(collapsed_reference_link ["[" "]"] @punctuation.delimiter)
(shortcut_link ["[" "]"] @punctuation.delimiter)

(html_tag) @markup.html
[(entity_reference) (numeric_character_reference)] @character.special
[(backslash_escape) (hard_line_break)] @string.escape
