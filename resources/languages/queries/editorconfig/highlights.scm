(header (glob) @type)
[(wildcard) (integer) (character_escape)] @constant
["[" "]" "{" "}" "," "/" ".." "-" "!"] @punctuation

(pair value: (string) @string)
((pair key: (property) @key value: (string) @number)
  (#any-of? @key "indent_size" "tab_width" "max_line_length")
  (#not-any-of? @number "tab" "off" "unset"))
((string) @constant (#any-of? @constant "true" "false" "off" "unset"))
(comment) @comment
