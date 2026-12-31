[(wildcard) (escaped_char) (ansi_c_escape) (range_notation) (boolean_value)] @constant
(range_notation ["[" "]"] @punctuation)
[(dir_sep) (attr_set)] @punctuation
[(attr_reset) (attr_unset) (macro_tag)] @keyword
[(attr_name) (builtin_attr)] @type
(macro_def macro_name: (attr_name) @function)
(string_value) @string
(comment) @comment
