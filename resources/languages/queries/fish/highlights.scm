(command name: (word) @function)
(function_definition name: [(word) (concatenation)] @function)

(variable_name) @constant

[
  "and" "begin" "case" "else" "end" "for" "function" "if" "in" "not" "or" "return" "switch" "while" "!"
  (break) (continue)
] @keyword

["(" ")" "[" "]" "{" "}" ";" "," "$"] @punctuation

[(integer) (float)] @number
[(double_quote_string) (single_quote_string)] @string

; Inside () is code again.
(command_substitution) @text
(command_substitution ["$" "(" ")"] @punctuation)
(variable_expansion "$" @punctuation)

(comment) @comment
