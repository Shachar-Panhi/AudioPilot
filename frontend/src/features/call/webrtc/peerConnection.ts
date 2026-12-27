import { MAX_BITRATE } from '../constants';
import { applyOpusSettings } from './opusSdp';

interface PeerConnectionHandlers {
  onIceCandidate: (candidate: RTCIceCandidate) => void;
  onRemoteStream: (stream: MediaStream) => void;
  onDataChannel: (channel: RTCDataChannel) => void;
}

const capAudioBitrate = (pc: RTCPeerConnection) => {
  for (const sender of pc.getSenders()) {
    if (sender.track?.kind !== 'audio') continue;
    const params = sender.getParameters();
    if (params.encodings && params.encodings.length > 0) {
      params.encodings[0].maxBitrate = MAX_BITRATE;
      sender.setParameters(params).catch(() => {});
    }
  }
};

// one per call
export const createPeerConnection = ({ onIceCandidate, onRemoteStream, onDataChannel }: PeerConnectionHandlers) => {
  const pc = new RTCPeerConnection();
  const queuedCandidates: RTCIceCandidateInit[] = [];

  pc.onicecandidate = ({ candidate }) => {
    if (candidate) onIceCandidate(candidate);
  };
  pc.ontrack = ({ streams, track }) => onRemoteStream(streams?.[0] ?? new MediaStream([track]));
  pc.ondatachannel = ({ channel }) => onDataChannel(channel);

  const addStream = (stream: MediaStream) => {
    stream.getTracks().forEach((track) => pc.addTrack(track, stream));
  };

  // the server always sends the offer. returns the answer's SDP
  const acceptOffer = async (offerSdp: string): Promise<string> => {
    await pc.setRemoteDescription(new RTCSessionDescription({ type: 'offer', sdp: offerSdp }));

    for (let candidate = queuedCandidates.shift(); candidate; candidate = queuedCandidates.shift()) {
      await pc.addIceCandidate(new RTCIceCandidate(candidate));
    }

    const answer = await pc.createAnswer();
    const answerSdp = applyOpusSettings(answer.sdp ?? '');
    await pc.setLocalDescription({ type: 'answer', sdp: answerSdp });
    capAudioBitrate(pc);
    return answerSdp;
  };

  const addIceCandidate = async (candidate: RTCIceCandidateInit) => {
    // the browser rejects candidates that arrive before the offer is set
    if (!pc.remoteDescription) {
      queuedCandidates.push(candidate);
      return;
    }
    await pc.addIceCandidate(new RTCIceCandidate(candidate));
  };

  return { addStream, acceptOffer, addIceCandidate, close: () => pc.close() };
};

export type PeerConnection = ReturnType<typeof createPeerConnection>;
