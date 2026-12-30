[(tag_name) (universal_selector) (nesting_selector)] @type
[(class_name) (id_name)] @function
(attribute_name) @keyword
(pseudo_class_selector (class_name) @keyword)
(pseudo_element_selector (tag_name) @keyword)
(function_name) @function
(keyframes_name) @function

[
  "@charset" "@import" "@keyframes" "@media" "@namespace" "@scope" "@supports" "and" "not" "of" "only" "or" "selector"
  (at_keyword) (important) (to) (from)
] @keyword

["(" ")" "[" "]" "{" "}" "," ";" ":" "::" "." "#"] @punctuation

[(integer_value) (float_value)] @number
(color_value) @constant
[(string_value) (attribute_selector (plain_value))] @string
[(comment) (js_comment)] @comment
