; The names after @ are the kinds in syntax.c. When two rules match the same text, the later one wins.

(call_expression function: (identifier) @function)
(call_expression function: (field_expression field: (field_identifier) @function))
(call_expression function: (scoped_identifier name: (identifier) @function))
(generic_function function: (identifier) @function)
(generic_function function: (field_expression field: (field_identifier) @function))
(generic_function function: (scoped_identifier name: (identifier) @function))
(macro_invocation macro: (identifier) @function "!" @function)
(macro_invocation macro: (scoped_identifier name: (identifier) @function) "!" @function)
(macro_definition name: (identifier) @function)

; Some(x) and Color::Red(x) look like calls.
(identifier) @type_if_capitalized
(identifier) @constant_if_uppercase

(function_item name: (identifier) @function)
(function_signature_item name: (identifier) @function)

[
  "as" "async" "await" "break" "const" "continue" "default" "dyn" "else" "enum" "extern" "fn" "for" "gen" "if" "impl"
  "in" "let" "loop" "macro_rules!" "match" "mod" "move" "pub" "raw" "ref" "return" "static" "struct" "trait" "type"
  "union" "unsafe" "use" "where" "while" "yield"
  (crate) (mutable_specifier) (self) (super)
] @keyword

(attribute_item "#" @keyword)
(inner_attribute_item "#" @keyword "!" @keyword)
(attribute (identifier) @keyword)

["(" ")" "[" "]" "{" "}" "," ";" ":" "::" "."] @punctuation
(type_arguments ["<" ">"] @punctuation)
(type_parameters ["<" ">"] @punctuation)

[(type_identifier) (primitive_type) (lifetime) (label)] @type
[(string_literal) (raw_string_literal) (char_literal)] @string
[(integer_literal) (float_literal)] @number
(boolean_literal) @constant

[(line_comment) (block_comment)] @comment
