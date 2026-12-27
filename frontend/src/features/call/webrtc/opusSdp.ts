import { FRAME_MS, MAX_BITRATE, SAMPLE_RATE } from '../constants';

// pins the Opus settings the backend depends on
export const applyOpusSettings = (sdp: string): string => {
  const tuned = sdp.replace(
    /(a=fmtp:\d+)(.*?)(?:\r\n|$)/,
    (_match, prefix, params) => {
      let p = params;
      const setParam = (key: string, value: number) => {
        const regex = new RegExp(`;?${key}=\\w+`, 'g');
        p = p.replace(regex, '');
        p += `;${key}=${value}`;
      };
      setParam('cbr', 1);
      setParam('maxaveragebitrate', MAX_BITRATE);
      setParam('ptime', FRAME_MS);
      setParam('minptime', FRAME_MS);
      setParam('maxptime', FRAME_MS);
      setParam('usedtx', 0);
      setParam('stereo', 0);
      setParam('sprop-stereo', 0);
      setParam('maxplaybackrate', SAMPLE_RATE);
      setParam('sprop-maxcapturerate', SAMPLE_RATE);
      return `${prefix}${p}\r\n`;
    }
  );

  if (tuned.includes('a=ptime:')) return tuned;
  return tuned.replace(
    /(m=audio[^\r\n]*\r\n)/,
    `$1a=ptime:${FRAME_MS}\r\na=maxptime:${FRAME_MS}\r\n`
  );
};
