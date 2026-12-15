import './App.css';
import { Jobs } from './components/Jobs';
import { Leaderboard } from './components/Leaderboard';
import { SubmitPanel } from './components/SubmitPanel';

export default function App() {
  return (
    <div className="app">
      <header className="appHeader">
        <h1 className="title">Trading Arena</h1>
        <p className="subtitle">Phase 1: Correctness · Phase 2: Speed</p>
      </header>
      <div className="topGrid">
        <SubmitPanel />
        <Leaderboard />
      </div>
      <Jobs />
    </div>
  );
}
