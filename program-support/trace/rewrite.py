"""Writes a copy of a student's main.cpp with calls to the line tracer in program-support/trace.

Every statement gets a call to worlds::line(N) in front of it, and every local variable and parameter
gets a watcher, which the tracer compares at each line to find what changed.
Nothing is inserted as a new line, so every statement keeps its line, and a #line directive at the top
keeps the compiler's messages, __builtin_LINE() and crash frames pointing at the student's lines.

Each struct and class at namespace scope also gets a hidden friend that describes its fields,
so the tracer can show a value such as Robot{moves: 1}.

Usage: python3 rewrite.py main.cpp > traced/main.cpp
Exits with 1, and writes nothing, if tree-sitter can't parse the file cleanly.
"""

import sys

import tree_sitter_cpp
from tree_sitter import Language, Parser

UNWRAP = ('reference_declarator', 'pointer_declarator', 'array_declarator', 'parenthesized_declarator')
PRIMITIVE = ('primitive_type', 'sized_type_specifier')


def line_of(node):
    return node.start_point[0] + 1


def name_of(declarator):
    """Returns the name a declarator declares, or None if it declares no plain name (a function, an operator)."""
    while declarator is not None and declarator.type in UNWRAP:
        declarator = declarator.child_by_field_name('declarator') or declarator.named_children[-1]
    if declarator is not None and declarator.type in ('identifier', 'field_identifier'):
        return declarator.text.decode()
    return None


class Rewriter:
    def __init__(self, source):
        self.source = source
        self.tree = Parser(Language(tree_sitter_cpp.language())).parse(source)
        self.insertions = []
        self.functions_done = set()

    def insert(self, offset, text):
        self.insertions.append((offset, len(self.insertions), text))

    def output(self):
        out = bytearray(self.source)
        for offset, _, text in sorted(self.insertions, key=lambda i: (-i[0], -i[1])):
            out[offset:offset] = text.encode()
        return '#include "worlds_trace.hpp"\n#line 1 "main.cpp"\n' + out.decode()

    # Statements

    def line_call(self, node, previous_line):
        """Puts a line call in front of a statement, unless the line has already started."""
        if line_of(node) != previous_line:
            self.insert(node.start_byte, 'worlds::line(%d); ' % line_of(node))
        return line_of(node)

    def block(self, block, previous_line=None):
        for child in block.named_children:
            previous_line = self.statement(child, previous_line)

    def body(self, node, previous_line, names=(), prefix=''):
        """Handles the body of an if, else, loop or catch, with braces around it if it has none.
        The prefix, then the watchers for `names` (a loop's own variables), go at the start of the body."""
        watchers = prefix + self.watchers(names)
        if node.type == 'compound_statement':
            if watchers:
                self.insert(node.start_byte + 1, watchers)
            self.block(node, previous_line)
        else:
            self.insert(node.start_byte, '{' + watchers + ' ')
            self.statement(node, previous_line)
            self.insert(node.end_byte, ' }')

    def statement(self, node, previous_line):
        """Rewrites one statement, and returns the last line that has started."""
        kind = node.type
        if kind in ('comment', 'empty_statement') or kind.startswith('preproc') or not node.is_named:
            return previous_line
        if kind == 'compound_statement':
            self.block(node, previous_line)
            return previous_line
        if kind == 'labeled_statement':
            return self.statement(node.named_children[-1], previous_line)
        if kind == 'case_statement':
            value = node.child_by_field_name('value')
            previous = None
            for child in node.named_children:
                if value is None or child.id != value.id:
                    previous = self.statement(child, previous)
            return previous_line
        if kind == 'try_statement':
            self.block(node.child_by_field_name('body'), previous_line)
            for clause in node.named_children:
                if clause.type == 'catch_clause':
                    self.body(clause.child_by_field_name('body'), line_of(clause))
            return previous_line
        if kind == 'for_statement':
            self.for_loop(node)
            return line_of(node)
        if kind == 'while_statement':
            self.while_loop(node, previous_line)
            return line_of(node)
        if kind == 'do_statement':
            self.do_loop(node, previous_line)
            return line_of(node)

        started = self.line_call(node, previous_line)
        if kind == 'declaration':
            self.insert(node.end_byte, self.declaration_watchers(node))
        if kind == 'if_statement':
            self.functions_in(node.child_by_field_name('condition'))
            self.body(node.child_by_field_name('consequence'), started)
            alternative = node.child_by_field_name('alternative')
            if alternative is not None:
                for child in alternative.named_children:
                    if child.type != 'comment':
                        self.body(child, started)
            return started
        elif kind == 'for_range_loop':
            self.functions_in(node.child_by_field_name('right'))
            declarator = node.child_by_field_name('declarator')
            names = self.binding_names(declarator)
            # The loop's line starts again on each pass after the first, before the pass sets the loop's variable.
            self.insert(node.start_byte, '{ bool worlds_again_ = false; ')
            again = ' if (worlds_again_) worlds::line(%d); worlds_again_ = true;' % started
            self.body(node.child_by_field_name('body'), started, names, again)
            self.insert(node.end_byte, ' }')
            return started
        elif kind == 'switch_statement':
            self.functions_in(node.child_by_field_name('condition'))
            self.block(node.child_by_field_name('body'))
            return started
        self.functions_in(node)
        return started

    def for_loop(self, node):
        """The loop's line starts each time its condition is checked, so it shows on every pass."""
        line = line_of(node)
        initializer = node.child_by_field_name('initializer')
        condition = node.child_by_field_name('condition')
        if condition is not None:
            self.insert(condition.start_byte, '(worlds::line(%d), ' % line)
            self.insert(condition.end_byte, ')')
        else:
            semicolons = [c for c in node.children if c.type == ';']
            # The initializer's own semicolon belongs to its declaration, so the loop's first `;` ends the empty condition.
            position = semicolons[-1].start_byte if initializer is None or initializer.type != 'declaration' else semicolons[0].start_byte
            self.insert(position, ' worlds::line(%d), true' % line)
        names = []
        for part in (initializer, condition, node.child_by_field_name('update')):
            if part is not None:
                self.functions_in(part)
        if initializer is not None and initializer.type == 'declaration':
            names = self.declared_names(initializer)
        self.body(node.child_by_field_name('body'), line, names)

    def while_loop(self, node, previous_line):
        line = line_of(node)
        condition = node.child_by_field_name('condition')
        value = condition.child_by_field_name('value')
        if value is not None and value.type != 'declaration' and condition.child_by_field_name('initializer') is None:
            self.insert(value.start_byte, '(worlds::line(%d), ' % line)
            self.insert(value.end_byte, ')')
        else:
            self.line_call(node, previous_line)
        self.functions_in(condition)
        self.body(node.child_by_field_name('body'), line)

    def do_loop(self, node, previous_line):
        started = self.line_call(node, previous_line)
        self.body(node.child_by_field_name('body'), started)
        condition = node.child_by_field_name('condition')
        # The condition's line is the line of `while`, which is often the line of the body's closing brace.
        while_line = line_of(condition)
        self.insert(condition.start_byte + 1, '(worlds::line(%d), ' % while_line)
        self.insert(condition.end_byte - 1, ')')
        self.functions_in(condition)

    # Variables

    def watchers(self, names, quiet=()):
        return ''.join(
            ' auto worlds_watch_%s = worlds::%s("%s", %s);' % (name, 'watch_quietly' if name in quiet else 'watch', name, name)
            for name in names)

    def binding_names(self, declarator):
        if declarator is None:
            return []
        if declarator.type == 'structured_binding_declarator':
            return [c.text.decode() for c in declarator.named_children if c.type == 'identifier']
        name = name_of(declarator)
        return [name] if name else []

    def declared_names(self, declaration, quiet=None):
        names = []
        type_node = declaration.child_by_field_name('type')
        for child in declaration.children_by_field_name('declarator'):
            if child.type == 'init_declarator':
                value = child.child_by_field_name('value')
                # A lambda converts to a function pointer, and then to true, so showing it would mislead.
                if value is not None and value.type == 'lambda_expression':
                    continue
                names += self.binding_names(child.child_by_field_name('declarator'))
            elif child.type in ('function_declarator',):
                continue
            else:
                found = self.binding_names(child)
                names += found
                # A number declared with no value holds whatever was in memory, so its first value isn't shown.
                if quiet is not None and type_node is not None and type_node.type in PRIMITIVE and child.type == 'identifier':
                    quiet.update(found)
        return names

    def declaration_watchers(self, declaration):
        quiet = set()
        names = self.declared_names(declaration, quiet)
        return self.watchers(names, quiet)

    # Functions and classes

    def functions_in(self, node):
        """Finds the functions, lambdas and classes inside a node that the statement walk doesn't enter."""
        if node is None:
            return
        for child in node.named_children:
            if child.type == 'function_definition':
                self.function(child)
            elif child.type == 'lambda_expression':
                self.lambda_function(child)
            elif child.type in ('class_specifier', 'struct_specifier'):
                self.class_body(child, local=node.type != 'translation_unit' and not self.at_namespace_scope(child))
                self.functions_in(child)
            elif child.type == 'compound_statement':
                continue
            else:
                self.functions_in(child)

    def at_namespace_scope(self, node):
        parent = node.parent
        while parent is not None:
            if parent.type in ('compound_statement', 'lambda_expression'):
                return False
            parent = parent.parent
        return True

    def function(self, node):
        body = node.child_by_field_name('body')
        if body is None or body.type != 'compound_statement' or body.id in self.functions_done:
            return
        self.functions_done.add(body.id)
        head = self.source[node.start_byte:body.start_byte]
        if b'constexpr' in head or b'consteval' in head:
            return
        declarator = node.child_by_field_name('declarator')
        while declarator is not None and declarator.type != 'function_declarator':
            declarator = declarator.child_by_field_name('declarator')
        if declarator is None:
            return
        name = declarator.child_by_field_name('declarator')
        is_main = name is not None and name.text == b'main' and self.at_namespace_scope(node)
        self.function_body(node, body, declarator.child_by_field_name('parameters'), is_main)

    def lambda_function(self, node):
        body = node.child_by_field_name('body')
        if body is None or body.id in self.functions_done:
            return
        self.functions_done.add(body.id)
        declarator = node.child_by_field_name('declarator')
        if declarator is not None and b'constexpr' in declarator.text:
            return
        parameters = declarator.child_by_field_name('parameters') if declarator is not None else None
        self.function_body(node, body, parameters, False)

    def function_body(self, node, body, parameters, is_main):
        names = []
        for parameter in parameters.named_children if parameters is not None else []:
            name = name_of(parameter.child_by_field_name('declarator'))
            if name:
                names.append(name)
        frame = 'worlds::Frame worlds_frame_(%d%s);' % (line_of(node), ', true' if is_main else '')
        self.insert(body.start_byte + 1, ' ' + frame + self.watchers(names) + ' ')
        self.block(body)

    def class_body(self, node, local):
        """Gives a class a hidden friend that describes its fields, which the tracer finds by argument-dependent lookup.
        A local class can't define a friend function, so its values show as ?."""
        name = node.child_by_field_name('name')
        body = node.child_by_field_name('body')
        if local or name is None or body is None or name.type != 'type_identifier':
            return
        fields = []
        for field in body.named_children:
            if field.type != 'field_declaration':
                continue
            if any(c.type == 'storage_class_specifier' for c in field.children):
                continue
            for declarator in field.children_by_field_name('declarator'):
                if declarator.type == 'function_declarator':
                    continue
                field_name = name_of(declarator)
                if field_name:
                    fields.append(field_name)
        parts = ' + ", " '.join('+ "%s: " + worlds::show(worlds_value.%s)' % (f, f) for f in fields)
        describe = (' friend std::string worlds_describe(const %s& worlds_value) { (void)worlds_value; '
                    'return std::string("%s{") %s + "}"; } ' % (name.text.decode(), name.text.decode(), parts))
        self.insert(body.end_byte - 1, describe)


def main():
    source = open(sys.argv[1], 'rb').read()
    rewriter = Rewriter(source)
    if rewriter.tree.root_node.has_error:
        sys.exit(1)
    rewriter.functions_in(rewriter.tree.root_node)
    sys.stdout.write(rewriter.output())


if __name__ == '__main__':
    main()
