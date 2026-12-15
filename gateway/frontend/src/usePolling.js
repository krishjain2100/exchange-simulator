import { useEffect, useState } from 'react';

const POLL_MS = 3000;

export function usePolling(url) {
  const [data, setData] = useState([]);

  useEffect(() => {
    let active = true;
    const load = async () => {
      try {
        const response = await fetch(url);
        if (!response.ok) throw new Error(`${url} returned ${response.status}`);
        const next = await response.json();
        if (active) setData(next);
      } catch (err) {
        console.error(err);
      }
    };
    load();
    const interval = setInterval(load, POLL_MS);
    return () => {
      active = false;
      clearInterval(interval);
    };
  }, [url]);

  return data;
}
