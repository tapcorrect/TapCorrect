// Test page: Atlassian's comment editor (the one in Jira comments), with the
// universal preset. window.__title(text) is defined by the page; F8 puts in
// window.__rest like an app's own autocomplete.
import React from 'react';
import { createRoot } from 'react-dom/client';
import { IntlProvider } from 'react-intl';
import { ComposableEditor } from '@atlaskit/editor-core/composable-editor';
import { useUniversalPreset } from '@atlaskit/editor-core/preset-universal';

const editorProps = {
  appearance: 'comment',
  allowTextColor: true,
  allowTables: true,
  allowPanel: true,
  allowRule: true,
  allowExpand: true,
  allowStatus: true,
  allowDate: true,
  allowTasksAndDecisions: true,
  allowHelpDialog: true,
};

let view = null;
const show = (v) => {
  view = v;
  const doc = v.state.doc;
  if (window.__title) window.__title(doc.textBetween(0, doc.content.size, '\n', ' '));
};

function App() {
  const preset = useUniversalPreset({ props: editorProps });
  return React.createElement(ComposableEditor, {
    ...editorProps,
    preset,
    shouldFocus: true,
    onEditorReady: (actions) => { setTimeout(() => { if (window.__title) window.__title(''); }, 300); },
    onChange: (v) => show(v),
  });
}

document.addEventListener('keydown', (ev) => {
  if (ev.key === 'F8' && view) {
    ev.preventDefault();
    view.dispatch(view.state.tr.insertText(window.__rest || ''));
  }
});

createRoot(document.getElementById('e')).render(
  React.createElement(IntlProvider, { locale: 'en' }, React.createElement(App)));
