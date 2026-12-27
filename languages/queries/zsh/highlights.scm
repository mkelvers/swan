(command_name (word) @function)
(function_definition name: (word) @function)

[(variable_name) (simple_variable_name) (special_variable_name)] @constant

[
  "always" "case" "coproc" "declare" "do" "done" "elif" "else" "end" "esac" "export" "fi" "float" "for" "foreach"
  "function" "if" "in" "integer" "local" "readonly" "repeat" "select" "then" "typeset" "unset" "unsetenv" "until"
  "while"
] @keyword

["(" ")" "((" "))" "[" "]" "[[" "]]" "{" "}" ";" ";;"] @punctuation

[(number) (file_descriptor)] @number
[
  (string) (raw_string) (ansi_c_string) (translated_string) (heredoc_body) (heredoc_start) (heredoc_end) (regex)
] @string

; Inside $() is code again.
[(command_substitution) (process_substitution) (arithmetic_expansion)] @text
(command_substitution ["$(" "`" ")"] @punctuation)
(process_substitution ["<(" ">(" ")"] @punctuation)
(arithmetic_expansion ["$((" "$[" "))" "]"] @punctuation)
(expansion ["${" "}"] @punctuation)
(variable_ref "$" @punctuation)
[(expansion_flags) (zsh_array_subscript_flags) (zsh_glob_qualifier) (zsh_extended_glob_flags)] @keyword

(comment) @comment
