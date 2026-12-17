; Added after the grammar's own highlight query. A later pattern wins over an
; earlier one on the same node.

; The receiver of a method gets its own colour.
((identifier) @variable.builtin
 (#match? @variable.builtin "^(self|cls)$"))

; Class names where they are defined.
(class_definition
  name: (identifier) @type)
