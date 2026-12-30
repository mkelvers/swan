; This grammar finds the paragraphs, and markdown_inline what is in them.
(inline) @code.markdown_inline
(pipe_table_cell) @code.markdown_inline

(atx_heading (inline) @keyword)
(setext_heading (paragraph) @keyword)

[
  (atx_h1_marker) (atx_h2_marker) (atx_h3_marker) (atx_h4_marker) (atx_h5_marker) (atx_h6_marker)
  (setext_h1_underline) (setext_h2_underline)
  (list_marker_plus) (list_marker_minus) (list_marker_star) (list_marker_dot) (list_marker_parenthesis)
  (task_list_marker_checked) (task_list_marker_unchecked)
  (block_quote_marker) (block_continuation) (thematic_break) (fenced_code_block_delimiter)
  (pipe_table_delimiter_row)
] @punctuation
(pipe_table_header "|" @punctuation)
(pipe_table_row "|" @punctuation)

(info_string) @type
(indented_code_block) @string
(link_label) @function
[(link_destination) (link_title)] @string
[(entity_reference) (numeric_character_reference) (backslash_escape)] @constant

(fenced_code_block (code_fence_content) @string)
(fenced_code_block (info_string (language) @language) (code_fence_content) @code)
(html_block) @code.html
(minus_metadata) @code.yaml
