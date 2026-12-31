(doctype) @keyword
[(tag_name) (erroneous_end_tag_name)] @type
(attribute_name) @keyword
[(attribute_value) (quoted_attribute_value)] @string
(entity) @constant
(comment) @comment

["<!" "<" ">" "</" "/>" "="] @punctuation

(style_element (raw_text) @code.css)
(script_element (raw_text) @code.javascript)

; While someone types, the end tag isn't there yet.
(ERROR (start_tag (tag_name) @type) . (raw_text) @code.css (#eq? @type "style"))
(ERROR (start_tag (tag_name) @type) . (raw_text) @code.javascript (#eq? @type "script"))
