(() => {
  const {lunr} = window;
  if (!lunr || !Intl.Segmenter) return;

  const han = /\p{Script=Han}/u;
  const segmenter = new Intl.Segmenter("zh-TW", {granularity: "word"});
  const tokenize = lunr.tokenizer;
  const trim = lunr.trimmer;

  // 預設去除標點時也會去掉中文字。保留中文詞，其餘照舊。
  // Lunr's default trimmer strips Han characters along with punctuation.
  lunr.trimmer = token => han.test(token.str) ? token : trim(token);
  lunr.Pipeline.registerFunction(lunr.trimmer, "trimWithHan");

  // 索引與查詢使用相同的斷詞方式，保留原文位置供搜尋結果標示。
  // Segment both queries and indexed text, preserving offsets for result highlights.
  lunr.tokenizer = (text, metadata) => tokenize(text, metadata).flatMap(token => {
    if (!token.metadata.position || !han.test(token.str)) return token;
    const offset = token.metadata.position[0];
    const words = [];
    for (const {segment, index, isWordLike} of segmenter.segment(token.str)) {
      if (isWordLike) {
        words.push(new lunr.Token(segment, {...token.metadata, position: [offset + index, segment.length]}));
      }
    }
    return words;
  });
  lunr.tokenizer.separator = tokenize.separator;
})();
