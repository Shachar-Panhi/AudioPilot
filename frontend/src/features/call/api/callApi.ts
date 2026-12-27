import axios from 'axios';

// returns the server's status, 'success' if the call was accepted
export const requestCall = async (
  apiUrl: string,
  sessionId: string,
  targetSessionId: string
): Promise<string | undefined> => {
  const response = await axios.post<{ status?: string }>(`${apiUrl}/api/call`, {
    session_id: sessionId,
    target_session_id: targetSessionId
  });
  return response.data.status;
};

export const requestEndCall = async (apiUrl: string, sessionId: string): Promise<void> => {
  await axios.post(`${apiUrl}/api/end_call`, { session_id: sessionId });
};

export const describeHttpError = (err: unknown): string =>
  axios.isAxiosError(err) ? err.response?.data?.status || err.message : String(err);
