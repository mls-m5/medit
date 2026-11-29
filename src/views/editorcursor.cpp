#include "editorcursor.h"
#include "views/editor.h"

Position EditorCursor::position() const {
    return _position;
}

void EditorCursor::position(const Position &newPosition) {
    _position = newPosition;
}

Editor &EditorCursor::editor() const {
    return *_editor;
}

void EditorCursor::editor(Editor *newEditor) {
    _editor = newEditor;
}

EditorCursor EditorCursor::fix() const {
    return {*_editor, _editor->fix(cursor())};
}

EditorCursor::EditorCursor(Editor &editor, Position position)
    : _position{position}
    , _editor{&editor} {}

EditorCursor::EditorCursor(Editor &editor)
    : _position{editor.cursor().pos()}
    , _editor{&editor} {}

EditorCursor::EditorCursor(Editor &editor, Cursor cursor)
    : _position{cursor.pos()}
    , _editor{&editor} {}

Cursor EditorCursor::cursor() const {
    return {_editor->buffer(), _position.x(), _position.y()};
}
