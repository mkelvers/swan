(strong_emphasis) @type
(emphasis) @type
(strikethrough) @comment
[(emphasis_delimiter) (code_span_delimiter)] @punctuation
(code_span) @string

[(link_text) (link_label) (image_description)] @function
[(link_destination) (link_title) (uri_autolink) (email_autolink)] @string
(inline_link ["[" "]" "(" ")"] @punctuation)
(image ["!" "[" "]" "(" ")"] @punctuation)
(full_reference_link ["[" "]"] @punctuation)
(collapsed_reference_link ["[" "]"] @punctuation)
(shortcut_link ["[" "]"] @punctuation)

[(entity_reference) (numeric_character_reference) (backslash_escape) (hard_line_break)] @constant
(latex_block) @string
(html_tag) @type
