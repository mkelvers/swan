(table [(bare_key) (dotted_key)] @type)
(table_array_element [(bare_key) (dotted_key)] @type)
[(string) (quoted_key)] @string
[(integer) (float) (offset_date_time) (local_date_time) (local_date) (local_time)] @number
(boolean) @constant
["." "," "[" "]" "[[" "]]" "{" "}"] @punctuation
(comment) @comment
