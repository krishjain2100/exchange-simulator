import { useEffect, useState } from 'react';

const POLL_MS = 3000;

// Keeps the last good `data` when a request fails. `data` is null until the first one succeeds.
export function usePolling(url) {
  const [state, setState] = useState({ data: null, failed: false });

  useEffect(() => {
    let active = true;
    const load = async () => {
      try {
        const response = await fetch(url);
        if (!response.ok) throw new Error(`${url} returned ${response.status}`);
        const data = await response.json();
        if (active) setState({ data, failed: false });
      } catch (err) {
        console.error(err);
        if (active) setState((previous) => ({ ...previous, failed: true }));
      }
    };
    load();
    const interval = setInterval(load, POLL_MS);
    return () => {
      active = false;
      clearInterval(interval);
    };
  }, [url]);

  return state;
}
