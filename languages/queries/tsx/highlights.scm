; The names after @ are the kinds in syntax.c. When two rules match the same text, the later one wins.

(call_expression function: (identifier) @function)
(call_expression function: (member_expression property: [(property_identifier) (private_property_identifier)] @function))
(decorator (identifier) @function)

; String(x) looks like a call.
(identifier) @type_if_capitalized
(identifier) @constant_if_uppercase

[
  (function_declaration name: (identifier) @function)
  (function_expression name: (identifier) @function)
  (function_signature name: (identifier) @function)
  (generator_function name: (identifier) @function)
  (generator_function_declaration name: (identifier) @function)
  (method_definition name: [(property_identifier) (private_property_identifier)] @function)
  (method_signature name: (property_identifier) @function)
  (abstract_method_signature name: (property_identifier) @function)
]
(variable_declarator name: (identifier) @function value: [(arrow_function) (function_expression)])
(assignment_expression left: (identifier) @function right: [(arrow_function) (function_expression)])
(assignment_expression
  left: (member_expression property: (property_identifier) @function)
  right: [(arrow_function) (function_expression)])
(pair key: (property_identifier) @function value: [(arrow_function) (function_expression)])
(public_field_definition name: (property_identifier) @function value: [(arrow_function) (function_expression)])

[
  "abstract" "accessor" "as" "assert" "asserts" "async" "await" "break" "case" "catch" "class" "const" "continue"
  "debugger" "declare" "default" "delete" "do" "else" "enum" "export" "extends" "finally" "for" "from" "function" "get"
  "global" "if" "implements" "import" "in" "infer" "instanceof" "interface" "is" "keyof" "let" "meta" "module"
  "namespace" "new" "of" "override" "private" "protected" "public" "readonly" "require" "return" "satisfies" "set"
  "static" "switch" "target" "throw" "try" "type" "typeof" "using" "var" "void" "while" "with" "yield"
  "@" (import) (this) (this_type) (super)
] @keyword

["(" ")" "[" "]" "{" "}" "{|" "|}" "," ";" ":" "." (optional_chain)] @punctuation
(type_arguments ["<" ">"] @punctuation)
(type_parameters ["<" ">"] @punctuation)

[(type_identifier) (predefined_type)] @type
[(number) (regex_flags)] @number
[(true) (false) (null) (undefined)] @constant

[(string) (template_string) (template_literal_type) (regex)] @string

; Inside ${} is code again.
[(template_substitution) (template_type)] @text
(template_substitution ["${" "}"] @punctuation)
(template_type ["${" "}"] @punctuation)

[(comment) (html_comment) (hash_bang_line)] @comment

(jsx_opening_element name: (identifier) @keyword)
(jsx_self_closing_element name: (identifier) @keyword)
(jsx_self_closing_element ["<" "/>"] @punctuation)
(jsx_closing_element name: (identifier) @keyword)
(jsx_closing_element ["</" ">"] @punctuation)
(jsx_opening_element ["<" ">"] @punctuation)
(jsx_opening_element name: (identifier) @type_if_capitalized)
(jsx_self_closing_element name: (identifier) @type_if_capitalized)
(jsx_closing_element name: (identifier) @type_if_capitalized)
(html_character_reference) @constant
