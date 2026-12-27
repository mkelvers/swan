(command_name (word) @function)
(function_definition name: (word) @function)

[(variable_name) (special_variable_name)] @constant

[
  "case" "declare" "do" "done" "elif" "else" "esac" "export" "fi" "for" "function" "if" "in" "local" "readonly" "select"
  "then" "typeset" "unset" "unsetenv" "until" "while"
] @keyword

["(" ")" "((" "))" "[" "]" "[[" "]]" "{" "}" ";" ";;" ";&" ";;&"] @punctuation

[(number) (file_descriptor)] @number
[(string) (raw_string) (ansi_c_string) (translated_string) (heredoc_body) (heredoc_start) (heredoc_end) (regex)] @string

; Inside $() is code again.
[(command_substitution) (process_substitution) (arithmetic_expansion)] @text
(command_substitution ["$(" "`" ")"] @punctuation)
(process_substitution ["<(" ">(" ")"] @punctuation)
(arithmetic_expansion ["$((" "$[" "))" "]"] @punctuation)
(expansion ["${" "}"] @punctuation)
(simple_expansion "$" @punctuation)

(comment) @comment
