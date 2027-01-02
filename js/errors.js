/** 첫 줄이 사용자가 할 일을 알려 주는 오류. 둘째 줄부터는 로그에만 남는다. 이 밖의 오류는 워커가 공통 안내로 바꾼다. */
export class GuidedError extends Error {}
