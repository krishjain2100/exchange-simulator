import { useState } from 'react';
import { shortJobId } from '../format';

export function SubmitPanel() {
  const [teamName, setTeamName] = useState('Team Alpha');
  const [file, setFile] = useState(null);
  const [status, setStatus] = useState('Ready');

  const handleUpload = async () => {
    if (!file) {
      alert('Select a .cpp file first.');
      return;
    }
    setStatus('Uploading…');
    const formData = new FormData();
    formData.append('team_name', teamName);
    formData.append('code_file', file);
    try {
      const response = await fetch('/api/submit', { method: 'POST', body: formData });
      const data = await response.json();
      setStatus(data.success ? `Queued · ${shortJobId(data.job_id)}` : data.message || 'Upload failed');
    } catch {
      setStatus('Cannot reach API');
    }
  };

  return (
    <section className="deployPanel panel">
      <h2 className="sectionTitle">Deploy Engine</h2>
      <label className="field">
        <span className="fieldLabel">Team</span>
        <input type="text" value={teamName} onChange={(e) => setTeamName(e.target.value)} className="input" />
      </label>
      <label className="field">
        <span className="fieldLabel">C++ source</span>
        <input type="file" accept=".cpp" onChange={(e) => setFile(e.target.files[0] || null)} className="input fileInput" />
      </label>
      <button type="button" onClick={handleUpload} className="submitBtn">Submit</button>
      <div className="statusLine"><span className={`statusDot ${status.startsWith('Queued') ? 'live' : ''}`} /><span>{status}</span></div>
    </section>
  );
}
