import './App.css';
import { Leaderboard } from './components/Leaderboard';
import { Runs } from './components/Runs';
import { SubmitForm } from './components/SubmitForm';
import { usePolling } from './usePolling';

export default function App() {
  const leaderboard = usePolling('/api/leaderboard');
  const jobs = usePolling('/api/jobs');

  return (
    <div className="app">
      <header className="appHeader">
        <h1>Trading Arena</h1>
        <p>Upload a C++ matching engine. It has to match orders correctly, then it’s ranked on speed.</p>
      </header>
      {(leaderboard.failed || jobs.failed) && (
        <p className="offline" role="status">Can’t reach the server. Retrying every few seconds.</p>
      )}
      <main>
        <SubmitForm />
        <Leaderboard entries={leaderboard.data} />
        <Runs jobs={jobs.data} />
      </main>
    </div>
  );
}
