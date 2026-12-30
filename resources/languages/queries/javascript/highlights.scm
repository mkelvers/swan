(call_expression function: (identifier) @function)
(call_expression function: (member_expression property: [(property_identifier) (private_property_identifier)] @function))
(decorator (identifier) @function)

; String(x) looks like a call, so these come after @function.
(identifier) @type_if_capitalized
(identifier) @constant_if_uppercase

[
  (function_declaration name: (identifier) @function)
  (function_expression name: (identifier) @function)
  (generator_function name: (identifier) @function)
  (generator_function_declaration name: (identifier) @function)
  (method_definition name: [(property_identifier) (private_property_identifier)] @function)
]
(variable_declarator name: (identifier) @function value: [(arrow_function) (function_expression)])
(assignment_expression left: (identifier) @function right: [(arrow_function) (function_expression)])
(assignment_expression
  left: (member_expression property: (property_identifier) @function)
  right: [(arrow_function) (function_expression)])
(pair key: (property_identifier) @function value: [(arrow_function) (function_expression)])
(field_definition property: (property_identifier) @function value: [(arrow_function) (function_expression)])

[
  "as" "async" "await" "break" "case" "catch" "class" "const" "continue" "debugger" "default" "delete" "do" "else"
  "export" "extends" "finally" "for" "from" "function" "get" "if" "import" "in" "instanceof" "let" "meta" "new" "of"
  "return" "set" "static" "static get" "switch" "target" "throw" "try" "typeof" "using" "var" "void" "while" "with"
  "yield"
  "@" (import) (this) (super)
] @keyword

["(" ")" "[" "]" "{" "}" "," ";" ":" "." (optional_chain)] @punctuation

[(number) (regex_flags)] @number
[(true) (false) (null) (undefined)] @constant

[(string) (template_string) (regex)] @string

; Inside ${} is code again.
(template_substitution) @text
(template_substitution ["${" "}"] @punctuation)

[(comment) (html_comment) (hash_bang_line)] @comment

; A small letter means an element of HTML, so only the others are names of functions.
(jsx_opening_element name: (_) @type)
(jsx_closing_element name: (_) @type)
(jsx_self_closing_element name: (_) @type)
(jsx_attribute . [(property_identifier) (jsx_namespace_name)] @keyword)
(jsx_opening_element ["<" ">"] @punctuation)
(jsx_closing_element ["</" ">"] @punctuation)
(jsx_self_closing_element ["<" "/>"] @punctuation)
(jsx_attribute "=" @punctuation)
(html_character_reference) @constant
