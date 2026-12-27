import { FRAME_MS, MAX_BITRATE, SAMPLE_RATE } from '../constants';

const OPUS_PARAMS: Record<string, number> = {
  cbr: 1,
  maxaveragebitrate: MAX_BITRATE,
  ptime: FRAME_MS,
  minptime: FRAME_MS,
  maxptime: FRAME_MS,
  usedtx: 0,
  stereo: 0,
  'sprop-stereo': 0,
  maxplaybackrate: SAMPLE_RATE,
  'sprop-maxcapturerate': SAMPLE_RATE,
};

// compares whole names, since "ptime" is also the end of "minptime"
const pinOpusParams = (params: string): string => {
  const kept = params
    .split(';')
    .map((param) => param.trim())
    .filter((param) => param && !Object.hasOwn(OPUS_PARAMS, param.split('=')[0]));
  const pinned = Object.entries(OPUS_PARAMS).map(([name, value]) => `${name}=${value}`);
  return [...kept, ...pinned].join(';');
};

// pins the Opus settings the backend depends on
export const applyOpusSettings = (sdp: string): string => {
  const payloadType = sdp.match(/^a=rtpmap:(\d+) opus\//im)?.[1];
  if (!payloadType) return sdp;

  const tuned = sdp.replace(
    new RegExp(`^(a=fmtp:${payloadType} )(.*)$`, 'm'),
    (_match, prefix: string, params: string) => prefix + pinOpusParams(params)
  );

  if (tuned.includes('a=ptime:')) return tuned;
  return tuned.replace(
    /(m=audio[^\r\n]*\r\n)/,
    `$1a=ptime:${FRAME_MS}\r\na=maxptime:${FRAME_MS}\r\n`
  );
};
