/**
 * Approve / Deny prompt.
 */

export default function ApprovalDialog({ session, username, busy, onApprove, onDeny }) {
  return (
    <div className="modal" role="dialog" aria-modal="true" aria-labelledby="approve-title">
      <div className="modal__panel">
        <h2 className="modal__title" id="approve-title">
          Unlock this Windows machine?
        </h2>

        <p className="modal__body">
          A sign-in request was scanned for session <code>{session.sessionId}</code>.
          Approving sends your saved credentials for <strong>{username}</strong> to
          that machine.
        </p>

        <p className="modal__warning">
          Only approve if you are standing in front of that machine right now.
        </p>

        <div className="modal__actions">
          {/* Deny first in DOM order so it also receives initial focus. */}
          <button type="button" className="btn btn--ghost" onClick={onDeny} disabled={busy}>
            Deny
          </button>
          <button
            type="button"
            className="btn btn--primary"
            onClick={onApprove}
            disabled={busy}
          >
            {busy ? 'Sending…' : 'Approve'}
          </button>
        </div>
      </div>
    </div>
  );
}
