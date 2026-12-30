; The names after @ are the kinds in rules.c. When two rules match the same text, the later one wins.

(identifier) @constant_if_uppercase
((identifier) @constant (#any-of? @constant "nil" "Nil"))
((identifier) @keyword (#any-of? @keyword "self" "super"))

[
  "_Alignas" "_Alignof" "_Atomic" "_Generic" "_Noreturn" "__attribute__" "__thread" "alignas" "alignof" "asm" "auto"
  "break" "case" "const" "constexpr" "continue" "default" "defined" "do" "else" "enum" "extern" "for" "goto" "if"
  "inline" "noreturn" "offsetof" "register" "restrict" "return" "sizeof" "static" "struct" "switch" "thread_local"
  "typedef" "union" "volatile" "while"
  "#define" "#elif" "#elifdef" "#elifndef" "#else" "#endif" "#if" "#ifdef" "#ifndef" "#include"
  (preproc_directive)
  "#import" "#undef"
  "@autoreleasepool" "@available" "@catch" "@compatibility_alias" "@dynamic" "@encode" "@end" "@finally"
  "@implementation" "@import" "@interface" "@optional" "@package" "@private" "@property" "@protected" "@protocol"
  "@public" "@required" "@selector" "@synchronized" "@synthesize" "@throw" "@try"
  "__autoreleasing" "__block" "__bridge" "__bridge_retained" "__bridge_transfer" "__kindof" "__strong"
  "__unsafe_unretained" "__weak" "_Nonnull" "_Nullable" "in" "typeof" "__typeof__"
] @keyword
(class_declaration "@" @keyword "class" @keyword)
(property_attribute (identifier) @keyword)
(property_attribute "=" (identifier) @function)

["(" ")" "[" "]" "{" "}" "," ";" ":" "::" "." "->"] @punctuation

[(string_literal) (system_lib_string) (char_literal)] @string
(number_literal) @number
[(null) (true) (false)] @constant
[(type_identifier) (primitive_type) (sized_type_specifier)] @type

["BOOL" "Class" "IMP" "SEL" "id"] @type
(class_declaration (identifier) @type)
(class_interface (identifier) @type)
(class_implementation (identifier) @type)
(protocol_declaration (identifier) @type)
(protocol_forward_declaration (identifier) @type)
(protocol_reference_list (identifier) @type)
(message_expression receiver: (identifier) @type_if_capitalized)

(method_definition (identifier) @function)
(method_declaration (identifier) @function)
(method_identifier (identifier) @function)
(message_expression method: (identifier) @function)
(selector_expression (identifier) @function)
(call_expression function: (identifier) @function)
(call_expression function: (field_expression field: (field_identifier) @function))
(function_declarator declarator: (identifier) @function)
(preproc_function_def name: (identifier) @function)

; Tree-sitter reads what a macro stands for as plain text.
(preproc_def value: (preproc_arg) @code)
(preproc_function_def value: (preproc_arg) @code)

(comment) @comment
