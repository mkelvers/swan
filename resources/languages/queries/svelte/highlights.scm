[(tag_name) (erroneous_end_tag_name)] @type
(attribute_name) @keyword
[(attribute_value) (quoted_attribute_value)] @string
(expression) @text
(entity) @constant
(comment) @comment

["if" "else if" "else" "then" "each" "as" "key" "await" "catch" "html" "const" "debug" "snippet" "render"] @keyword

["<" ">" "</" "/>" "=" "{" "}" "#" ":" "/" "@"] @punctuation

(style_element (raw_text) @code.css)

; TypeScript can read JavaScript too.
(script_element (raw_text) @code.typescript)
(expression (svelte_raw_text) @code.typescript)
(if_start (svelte_raw_text) @code.typescript)
(else_if_start (svelte_raw_text) @code.typescript)
(each_start identifier: (svelte_raw_text) @code.typescript)
(await_start (svelte_raw_text) @code.typescript)
(key_start (svelte_raw_text) @code.typescript)
(html_tag (svelte_raw_text) @code.typescript)
(const_tag (svelte_raw_text) @code.typescript)
(debug_tag (svelte_raw_text) @code.typescript)
(render_tag (svelte_raw_text) @code.typescript)

; While someone types, the end tag isn't there yet.
(ERROR (start_tag (tag_name) @type) . (raw_text) @code.css (#eq? @type "style"))
(ERROR (start_tag (tag_name) @type) . (raw_text) @code.typescript (#eq? @type "script"))
