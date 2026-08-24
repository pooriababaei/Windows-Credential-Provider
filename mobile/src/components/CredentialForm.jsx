/**
 * Registration / edit form for the stored Windows credentials.
 *
 * Prompts when nothing is registered, and allows viewing and editing when something is.
 * `existing` decides which mode.
 */

import { useState } from 'react';

export default function CredentialForm({ existing, onSave, onCancel }) {
  const [username, setUsername] = useState(existing?.username ?? '');
  const [password, setPassword] = useState(existing?.password ?? '');

  const [reveal, setReveal] = useState(false);
  const [error, setError] = useState(null);

  function submit(event) {
    event.preventDefault();

    if (!username.trim()) {
      setError('Enter your Windows username.');
      return;
    }

    onSave({ username: username.trim(), password });
  }

  return (
    <form className="card" onSubmit={submit}>
      <h2 className="card__title">
        {existing ? 'Your Windows credentials' : 'Register this device'}
      </h2>
      <p className="card__subtitle">
        {existing
          ? 'These are stored on this device and sent only when you approve an unlock.'
          : 'Enter the account used to sign in to the Windows machine you want to unlock.'}
      </p>

      <label className="field">
        <span className="field__label">Username</span>
        <input
          className="field__input"
          type="text"
          value={username}
          onChange={(e) => setUsername(e.target.value)}
          autoCapitalize="none"
          autoCorrect="off"
          spellCheck="false"
          autoComplete="username"
          placeholder="Your account username"
        />
      </label>

      <label className="field">
        <span className="field__label">Password</span>
        <div className="field__row">
          <input
            className="field__input"
            type={reveal ? 'text' : 'password'}
            value={password}
            onChange={(e) => setPassword(e.target.value)}
            autoCapitalize="none"
            autoCorrect="off"
            spellCheck="false"
            autoComplete="current-password"
          />
          <button
            type="button"
            className="btn btn--small"
            onClick={() => setReveal((v) => !v)}
            aria-label={reveal ? 'Hide password' : 'Show password'}
          >
            {reveal ? 'Hide' : 'Show'}
          </button>
        </div>
      </label>

      {error && <p className="alert alert--error">{error}</p>}

      <div className="card__actions">
        <button type="submit" className="btn btn--primary">
          {existing ? 'Save changes' : 'Save'}
        </button>
        {onCancel && (
          <button type="button" className="btn btn--ghost" onClick={onCancel}>
            Cancel
          </button>
        )}
      </div>
    </form>
  );
}
