(call_expression function: (identifier) @function)
(call_expression function: (selector_expression field: (field_identifier) @function))
(type_instantiation_expression type: (type_identifier) @function)
(function_declaration name: (identifier) @function)
(method_declaration name: (field_identifier) @function)
(method_elem name: (field_identifier) @function)

(type_identifier) @type

[
  "break" "case" "chan" "const" "continue" "default" "defer" "else" "fallthrough" "for" "func" "go" "goto" "if"
  "import" "interface" "map" "package" "range" "return" "select" "struct" "switch" "type" "var"
] @keyword

["(" ")" "[" "]" "{" "}" "," ";" ":" "."] @punctuation

[(int_literal) (float_literal) (imaginary_literal)] @number
[(true) (false) (nil) (iota)] @constant
[(interpreted_string_literal) (raw_string_literal) (rune_literal)] @string
(comment) @comment
