import { useRef, useState } from 'react';

const TEAM_KEY = 'team_name';

async function submitEngine(team, file) {
  const body = new FormData();
  body.append('team_name', team);
  body.append('code_file', file);
  const response = await fetch('/api/submit', { method: 'POST', body });
  const result = await response.json();
  if (!result.success) throw new Error(result.message);
  return result.job_id;
}

export function SubmitForm() {
  const [team, setTeam] = useState(() => localStorage.getItem(TEAM_KEY) ?? '');
  const [file, setFile] = useState(null);
  const [dragging, setDragging] = useState(false);
  const [sending, setSending] = useState(false);
  const [message, setMessage] = useState(null);
  const fileInput = useRef(null);

  const chooseFile = (chosen) => {
    setFile(chosen ?? null);
    setMessage(null);
  };

  const handleDrop = (event) => {
    event.preventDefault();
    setDragging(false);
    chooseFile(event.dataTransfer.files[0]);
  };

  const handleSubmit = async (event) => {
    event.preventDefault();
    if (!file) {
      setMessage({ kind: 'error', text: 'Choose a .cpp file first.' });
      return;
    }
    setSending(true);
    try {
      const jobId = await submitEngine(team, file);
      localStorage.setItem(TEAM_KEY, team);
      setMessage({ kind: 'ok', text: `${file.name} is queued as ${jobId}.` });
      setFile(null);
      fileInput.current.value = '';
    } catch (err) {
      setMessage({ kind: 'error', text: `Upload failed: ${err.message}` });
    } finally {
      setSending(false);
    }
  };

  return (
    <form className="submitForm" onSubmit={handleSubmit}>
      <label className="teamField">
        <span className="fieldLabel">Team</span>
        <input
          type="text"
          value={team}
          onChange={(event) => setTeam(event.target.value)}
          placeholder="Your team name"
          maxLength={40}
          required
        />
      </label>
      <label
        className={`fileField ${dragging ? 'dragging' : ''}`}
        onDragOver={(event) => { event.preventDefault(); setDragging(true); }}
        onDragLeave={() => setDragging(false)}
        onDrop={handleDrop}
      >
        <span className="fieldLabel">Engine source</span>
        <input
          ref={fileInput}
          type="file"
          accept=".cpp,.cc,.cxx"
          className="visuallyHidden"
          onChange={(event) => chooseFile(event.target.files[0])}
        />
        <span className={`fileBox ${file ? 'chosen' : ''}`}>
          {file ? file.name : 'Drop a .cpp file here, or click to choose'}
        </span>
      </label>
      <button type="submit" disabled={sending}>{sending ? 'Uploading…' : 'Submit engine'}</button>
      <p className={`formMessage ${message?.kind ?? ''}`} role="status">{message?.text}</p>
    </form>
  );
}
