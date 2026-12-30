#ifndef TARN_HEADER_ACCOUNT_H
#define TARN_HEADER_ACCOUNT_H

#include "header_sentence.h"

/**
 * Adds to the file's not_shown every token and every documentation comment that is neither in one of its declarations,
 * nor a comment of one, nor passed over as declaring nothing. So nothing the reader does not know falls out in silence.
 */
void header_account_for_all(header_reader *reader);

#endif
