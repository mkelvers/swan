(identifier) @type_if_capitalized
(identifier) @constant_if_uppercase

(call_expression function: (identifier) @function)
(call_expression function: (field_expression field: (field_identifier) @function))
(call_expression function: (scoped_identifier name: (identifier) @function))
(generic_function function: (identifier) @function)
(generic_function function: (scoped_identifier name: (identifier) @function))
(generic_function function: (field_expression field: (field_identifier) @function))

; Some(x) looks like a call.
(call_expression function: (identifier) @type_if_capitalized)
(call_expression function: (scoped_identifier name: (identifier) @type_if_capitalized))

(function_item name: (identifier) @function)
(function_signature_item name: (identifier) @function)
(macro_definition name: (identifier) @function)
(macro_invocation macro: (identifier) @function "!" @function)
(macro_invocation macro: (scoped_identifier name: (identifier) @function) "!" @function)

[(type_identifier) (primitive_type)] @type

[
  "as" "async" "await" "break" "const" "continue" "default" "dyn" "else" "enum" "extern" "fn" "for" "gen" "if" "impl"
  "in" "let" "loop" "macro_rules!" "match" "mod" "move" "pub" "raw" "ref" "return" "static" "struct" "trait" "try"
  "type" "union" "unsafe" "use" "where" "while" "yield"
  (crate) (mutable_specifier) (self) (super)
] @keyword

["(" ")" "[" "]" "{" "}" "," ";" ":" "::" "."] @punctuation
(type_arguments ["<" ">"] @punctuation)
(type_parameters ["<" ">"] @punctuation)

(lifetime) @constant
(label) @constant
(attribute_item "#" @punctuation)
(inner_attribute_item ["#" "!"] @punctuation)
(attribute (identifier) @keyword)

[(integer_literal) (float_literal)] @number
(boolean_literal) @constant
[(string_literal) (raw_string_literal) (char_literal)] @string
[(line_comment) (block_comment) (shebang)] @comment
