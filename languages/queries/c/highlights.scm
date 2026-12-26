; The names after @ are the kinds in rules.c. When two rules match the same text, the later one wins.

(identifier) @constant_if_uppercase

[
  "_Alignas" "_Alignof" "_Atomic" "_Generic" "_Noreturn" "__attribute__" "__thread" "alignas" "alignof" "asm" "auto"
  "break" "case" "const" "constexpr" "continue" "default" "defined" "do" "else" "enum" "extern" "for" "goto" "if"
  "inline" "noreturn" "offsetof" "register" "restrict" "return" "sizeof" "static" "struct" "switch" "thread_local"
  "typedef" "union" "volatile" "while"
  "#define" "#elif" "#elifdef" "#elifndef" "#else" "#endif" "#if" "#ifdef" "#ifndef" "#include"
  (preproc_directive)
] @keyword

["(" ")" "[" "]" "[[" "]]" "{" "}" "," ";" ":" "::" "." "->"] @punctuation

[(string_literal) (system_lib_string) (char_literal)] @string
(number_literal) @number
[(null) (true) (false)] @constant
[(type_identifier) (primitive_type) (sized_type_specifier)] @type

(call_expression function: (identifier) @function)
(call_expression function: (field_expression field: (field_identifier) @function))
(function_declarator declarator: (identifier) @function)
(preproc_function_def name: (identifier) @function)

; Tree-sitter reads what a macro stands for as plain text.
(preproc_def value: (preproc_arg) @code)
(preproc_function_def value: (preproc_arg) @code)

(comment) @comment
