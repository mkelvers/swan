[(string_scalar) (double_quote_scalar) (single_quote_scalar) (block_scalar)] @string
[(integer_scalar) (float_scalar) (timestamp_scalar)] @number
[(boolean_scalar) (null_scalar)] @constant

(block_mapping_pair key: (flow_node (plain_scalar (_) @text)))
(block_mapping_pair key: (flow_node [(double_quote_scalar) (single_quote_scalar)] @text))
(flow_pair key: (flow_node (plain_scalar (_) @text)))
(flow_pair key: (flow_node [(double_quote_scalar) (single_quote_scalar)] @text))

[(anchor) (alias)] @function
(tag) @type
[(yaml_directive) (tag_directive) (reserved_directive)] @keyword

["[" "]" "{" "}" "," ":" "-" "?" "---" "..."] @punctuation

(comment) @comment
