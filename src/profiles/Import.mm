#import "Import.h"
#import "../app/Localization.h"
#import <PDFKit/PDFKit.h>
#import <Vision/Vision.h>
#include "ImportParser.h"

namespace {
using namespace heqimport;
constexpr NSUInteger maxBytes = 32 * 1024 * 1024;
constexpr NSUInteger maxText = 2 * 1024 * 1024;

NSString *ns(const string &s) {
    return [[NSString alloc] initWithBytes:s.data() length:s.size() encoding:NSUTF8StringEncoding];
}
string utf8(NSString *s) {
    if (!s.length) return {};
    const char *p = s.UTF8String;
    if (!p) fail(importText("Не удалось прочитать текст."));
    auto n = [s lengthOfBytesUsingEncoding:NSUTF8StringEncoding];
    if (std::char_traits<char>::length(p) != n) fail(importText("Недопустимый нулевой символ в тексте."));
    return string(p, n);
}
void report(NSError **out, NSString *description) {
    if (out) *out = [NSError errorWithDomain:@"local.haleq.import" code:1
                                    userInfo:@{NSLocalizedDescriptionKey:description ?: OT(@"Ошибка импорта.")}];
}

NSDictionary *dictionary(const Profile &p) {
    NSMutableArray *bands = [NSMutableArray array];
    for (auto &b : p.bands) {
        NSMutableDictionary *entry = [@{@"type":@(b.type), @"hz":@(b.hz), @"db":@(b.db),
            @"q":@(b.q), @"enabled":@(b.enabled), @"channel":@(b.channel)} mutableCopy];
        if (!b.note.empty()) entry[@"note"] = ns(b.note);
        [bands addObject:entry];
    }
    NSMutableDictionary *result = [@{@"name":ns(p.name), @"preamp":@(p.preamp), @"bands":bands} mutableCopy];
    if (!p.details.empty()) result[@"details"] = ns(p.details);
    if (!p.identifier.empty()) result[@"id"] = ns(p.identifier);
    if (!p.warning.empty()) result[@"warning"] = ns(p.warning);
    if (!p.source.empty()) result[@"source"] = ns(p.source);
    if (!p.license.empty()) result[@"license"] = ns(p.license);
    if (!p.attribution.empty()) result[@"attribution"] = ns(p.attribution);
    if (!p.author.empty()) result[@"author"] = ns(p.author);
    if (!p.link.empty()) result[@"link"] = ns(p.link);
    if (!p.note.empty()) result[@"note"] = ns(p.note);
    return result;
}
string metadata(NSDictionary *d, NSString *key) {
    id v = d[key];
    if (!v) return {};
    if (![v isKindOfClass:NSString.class] || [v length] > 2048)
        fail(importText("Неверное текстовое поле «") + utf8(key) + importText("»."));
    return utf8(v);
}
double numeric(NSDictionary *d, NSString *key) {
    id v = d[key];
    if (![v isKindOfClass:NSNumber.class] ||
        (![key isEqualToString:@"enabled"] && CFGetTypeID((__bridge CFTypeRef)v) == CFBooleanGetTypeID()) ||
        !std::isfinite([v doubleValue])) fail(importText("Не хватает числа в поле «") + utf8(key) + importText("»."));
    return [v doubleValue];
}
int option(NSDictionary *d, NSString *key, int limit) {
    double n = numeric(d, key);
    if (n != std::floor(n) || n < 0 || n > limit) fail(importText("Ошибка в поле «") + utf8(key) + importText("»."));
    return int(n);
}
Profile fromJSON(NSDictionary *d) {
    if (![d isKindOfClass:NSDictionary.class] || ![d[@"bands"] isKindOfClass:NSArray.class] ||
        [d[@"bands"] count] > 32) fail(importText("Ожидается профиль Overtone с массивом bands до 32 полос."));
    Profile p;
    p.name = trim(metadata(d, @"name"));
    if (p.name.empty()) fail(importText("В JSON отсутствует название профиля."));
    p.preamp = numeric(d, @"preamp");
    p.source = metadata(d, @"source");
    p.details = metadata(d, @"details");
    p.identifier = metadata(d, @"id");
    p.license = metadata(d, @"license");
    p.attribution = metadata(d, @"attribution");
    p.author = metadata(d, @"author");
    p.link = metadata(d, @"link");
    p.note = metadata(d, @"note");
    p.warning = metadata(d, @"warning");
    for (NSDictionary *b in d[@"bands"]) {
        if (![b isKindOfClass:NSDictionary.class]) fail(importText("Элемент bands должен быть объектом JSON."));
        p.bands.push_back({option(b, @"type", 5), numeric(b, @"hz"), numeric(b, @"db"), numeric(b, @"q"),
                           bool(option(b, @"enabled", 1)), option(b, @"channel", 2), metadata(b, @"note")});
    }
    check(p);
    return p;
}

string squiglinkName(NSString *raw) {
    if (!raw.length) return {};
    // Copy URL puts encodeURIComponent(name) into URLSearchParams. Without
    // the site's catalog we use its fallback for ambiguous underscores.
    NSString *name = [raw stringByReplacingOccurrencesOfString:@"+" withString:@" "];
    name = name.stringByRemovingPercentEncoding.stringByRemovingPercentEncoding;
    if (!name || name.length > 256 ||
        [name rangeOfCharacterFromSet:NSCharacterSet.controlCharacterSet].location != NSNotFound ||
        [name rangeOfCharacterFromSet:NSCharacterSet.newlineCharacterSet].location != NSNotFound)
        fail(importText("Проверьте название модели и цели Squiglink. Допустимо до 256 символов в каждом названии."));
    return trim(utf8([name stringByReplacingOccurrencesOfString:@"_" withString:@" "]));
}

Profile squiglink(NSString *text) {
    if (text.length > 16384) fail(importText("Ссылка Squiglink длиннее 16 384 символов."));
    NSURLComponents *url = [NSURLComponents componentsWithString:text encodingInvalidCharacters:NO];
    static const std::regex domain(R"(([a-z0-9](?:[a-z0-9-]{0,61}[a-z0-9])?\.)*squig\.link)");
    if (![url.scheme.lowercaseString isEqual:@"https"] || url.rangeOfUser.location != NSNotFound ||
        url.rangeOfPort.location != NSNotFound || url.encodedHost.length > 253 ||
        !std::regex_match(utf8(url.encodedHost.lowercaseString), domain))
        fail(importText("Нужна HTTPS-ссылка с сайта squig.link или его поддомена."));

    // Only these three keys can contribute to the snapshot. Never retain or
    // echo the URL, which can also include measurements and listening data.
    NSMutableDictionary<NSString *, NSString *> *params = [NSMutableDictionary dictionary];
    for (NSURLQueryItem *item in url.percentEncodedQueryItems) {
        NSString *key = item.name.stringByRemovingPercentEncoding;
        if (![key isEqual:@"eqFilters"] && ![key isEqual:@"eqModel"] && ![key isEqual:@"eqTarget"]) continue;
        if (params[key]) fail(importText("Повторяется параметр Squiglink. Скопируйте ссылку заново."));
        params[key] = item.value ?: @"";
    }
    NSString *filters = params[@"eqFilters"];
    if (!filters.length)
        fail(importText("В ссылке нет фильтров. В Squiglink откройте Equalizer и нажмите Copy URL. При включённом 2-Channel Support сайт не добавляет фильтры в ссылку."));
    if (filters.length > 4096) fail(importText("Параметр eqFilters длиннее 4096 символов."));
    // v2 uses unpadded Base64URL. Check the round trip to reject truncated
    // or non-canonical encodings even if Foundation accepts them.
    NSString *base64 = [[filters stringByReplacingOccurrencesOfString:@"-" withString:@"+"]
                              stringByReplacingOccurrencesOfString:@"_" withString:@"/"];
    base64 = [base64 stringByPaddingToLength:(base64.length + 3) / 4 * 4 withString:@"=" startingAtIndex:0];
    NSData *data = [[NSData alloc] initWithBase64EncodedString:base64 options:0];
    if ([filters rangeOfCharacterFromSet:[NSCharacterSet characterSetWithCharactersInString:@"+/="]].location != NSNotFound ||
        !data.length || ![[data base64EncodedStringWithOptions:0] isEqual:base64])
        fail(importText("Повреждены данные eqFilters. Скопируйте ссылку заново."));
    Profile p = squiglinkFilters(string(static_cast<const char *>(data.bytes), data.length));
    p.name = squiglinkName(params[@"eqModel"]);
    if (p.name.empty()) p.name = p.source;
    const auto target = squiglinkName(params[@"eqTarget"]);
    if (!target.empty()) p.details = importText("Цель — ") + target;
    return p;
}

NSArray<NSDictionary *> *parseText(NSString *raw, NSString *fallback) {
    if (!raw.length || raw.length > maxText) fail(importText("Ожидается текст объёмом до 2 млн символов."));
    NSString *text = [raw stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet];
    if ([text hasPrefix:@"\ufeff"]) text = [text substringFromIndex:1];
    if ([text rangeOfString:@"http" options:NSAnchoredSearch | NSCaseInsensitiveSearch].location == 0)
        return @[dictionary(squiglink(text))];
    if ([text hasPrefix:@"{"] || [text hasPrefix:@"["]) {
        NSError *e = nil;
        id obj = [NSJSONSerialization JSONObjectWithData:[text dataUsingEncoding:NSUTF8StringEncoding]
                                                options:0 error:&e];
        if (!obj) fail(utf8(e.localizedDescription));
        NSArray *items = [obj isKindOfClass:NSArray.class] ? obj : @[obj];
        if (!items.count || items.count > 1024) fail(importText("Ожидается от одного до 1024 профилей Overtone."));
        NSMutableArray *out = [NSMutableArray array];
        for (NSDictionary *item in items) [out addObject:dictionary(fromJSON(item))];
        return out;
    }
    string input = utf8(text);
    bool isTable = false;
    for (const auto &line : lines(input)) {
        const string s = packed(line);
        if (s.rfind("BAND", 0) == 0 && s.size() >= 5 && s[4] >= '0' && s[4] <= '9') {
            isTable = true;
            break;
        }
    }
    Profile p = isTable ? table(input) : apo(input);
    if (p.name.empty()) p.name = utf8(fallback);
    if (p.source.empty()) p.source = isTable ? importText("Таблица EQ") : "Equalizer APO";
    if (isTable) warn(p, importText("Проверьте знаки и столбец Q по оригиналу."));
    return @[dictionary(p)];
}

// PDFKit on macOS 15 inserts line breaks into page.string but does not
// assign them character boxes. Probe the last visible character to support
// both index conventions. Measure whole words so the small ink bounds of
// minus signs, underscores and decimal points cannot create separate rows.
string pageText(PDFPage *page) {
    NSString *s = page.string;
    if (s.length > 60000) fail(importText("Слишком много текста на странице PDF."));
    NSCharacterSet *spaces = NSCharacterSet.whitespaceAndNewlineCharacterSet;
    NSCharacterSet *breaks = NSCharacterSet.newlineCharacterSet;
    const NSUInteger count = std::min(page.numberOfCharacters, s.length);
    NSUInteger end = count;
    while (end && [spaces characterIsMember:[s characterAtIndex:end - 1]]) --end;
    if (!end) return {};
    const bool skipBreaks = CGRectIsEmpty([page characterBoundsAtIndex:end - 1]);
    auto transform = CGPDFPageGetDrawingTransform(page.pageRef, kCGPDFCropBox,
        CGRectMake(0, 0, 1000, 1000), 0, true);
    std::vector<Token> tokens;
    for (NSUInteger i = 0, glyph = 0; i < end;) {
        unichar c = [s characterAtIndex:i];
        if ([spaces characterIsMember:c]) {
            if (!skipBreaks || ![breaks characterIsMember:c]) ++glyph;
            ++i;
            continue;
        }
        NSUInteger start = i;
        CGRect box = CGRectNull;
        while (i < end && ![spaces characterIsMember:[s characterAtIndex:i]]) {
            CGRect ink = [page characterBoundsAtIndex:glyph++];
            if (!CGRectIsEmpty(ink) && !CGRectIsInfinite(ink)) box = CGRectUnion(box, ink);
            ++i;
        }
        if (CGRectIsNull(box)) continue;
        box = CGRectApplyAffineTransform(box, transform);
        double x = CGRectGetMinX(box), right = CGRectGetMaxX(box), y = CGRectGetMidY(box), h = box.size.height;
        if (!std::isfinite(x + right + y + h) || h <= 0) continue;
        tokens.push_back({x, right, -y, h, utf8([s substringWithRange:NSMakeRange(start, i - start)])});
    }
    return layout(tokens);
}

// Local OCR for pages without a usable text layer. Disable word correction:
// it can alter numeric parameters, units and filter tokens. Never auto-apply.
string ocr(PDFPage *page) {
    CGRect bounds = [page boundsForBox:kPDFDisplayBoxCropBox];
    double w = bounds.size.width, h = bounds.size.height;
    if (!std::isfinite(w + h) || w <= 0 || h <= 0) fail(importText("Некорректный размер страницы PDF."));
    const double scale = 3600 / std::max(w, h);
    if (!std::isfinite(scale) || std::min(w, h) * scale < 100) fail(importText("Нестандартный размер страницы PDF."));
    size_t width = std::lround(w * scale), height = std::lround(h * scale);
    auto space = CGColorSpaceCreateDeviceGray();
    CGContextRef ctx = CGBitmapContextCreate(nullptr, width, height, 8, 0, space, kCGImageAlphaNone);
    CGColorSpaceRelease(space);
    if (!ctx) fail(importText("Не удалось подготовить страницу для распознавания."));
    CGRect frame = CGRectMake(0, 0, width, height);
    CGContextSetGrayFillColor(ctx, 1, 1);
    CGContextFillRect(ctx, frame);
    CGContextConcatCTM(ctx, CGPDFPageGetDrawingTransform(page.pageRef, kCGPDFCropBox, frame, 0, true));
    CGContextDrawPDFPage(ctx, page.pageRef);
    CGImageRef image = CGBitmapContextCreateImage(ctx);
    CGContextRelease(ctx);
    if (!image) fail(importText("Не удалось создать изображение страницы."));
    VNImageRequestHandler *handler = [[VNImageRequestHandler alloc] initWithCGImage:image options:@{}];
    CGImageRelease(image);
    VNRecognizeTextRequest *request = [[VNRecognizeTextRequest alloc] init];
    request.recognitionLevel = VNRequestTextRecognitionLevelAccurate;
    request.recognitionLanguages = @[@"en-US"];
    request.usesLanguageCorrection = NO;
    request.minimumTextHeight = 0.003f;
    NSError *e = nil;
    if (![handler performRequests:@[request] error:&e]) fail("Vision. " + utf8(e.localizedDescription));
    std::vector<Token> tokens;
    for (VNRecognizedTextObservation *obs in request.results) {
        NSString *text = [obs topCandidates:1].firstObject.string;
        if (!text.length) continue;
        CGRect b = obs.boundingBox;
        tokens.push_back({CGRectGetMinX(b) * width, CGRectGetMaxX(b) * width,
                          -CGRectGetMidY(b) * height, b.size.height * height, utf8(text)});
    }
    return layout(tokens);
}

NSArray<NSDictionary *> *pdf(NSData *data, NSString *filename) {
    PDFDocument *doc = [[PDFDocument alloc] initWithData:data];
    if (!doc || doc.isLocked || !doc.pageCount) fail(importText("PDF не читается или защищён паролем."));
    if (doc.pageCount > 32) fail(importText("Выберите документ до 32 страниц."));
    NSMutableArray *result = [NSMutableArray array];
    for (NSUInteger i = 0; i < doc.pageCount; ++i) @autoreleasepool {
        const string index = std::to_string(i + 1);
        try {
            PDFPage *page = [doc pageAtIndex:i];
            if (!page.pageRef) fail(importText("Страница PDF не читается."));
            auto ordered = pageText(page);
            bool useOCR = packed(ordered).find("BAND1") == string::npos;
            Profile p = table(useOCR ? ocr(page) : ordered);
            if (p.name.empty()) p.name = utf8(filename);
            p.source = utf8(filename) + ".pdf · " + index;
            if (doc.pageCount > 1) {
                p.name += " · " + index + "/" + std::to_string(doc.pageCount);
                warn(p, importText("Это одна страница документа. Проверьте, продолжается ли профиль на соседних страницах."));
            }
            if (useOCR) warn(p, importText("Распознано через Vision. Сверьте каждую цифру, знаки и число полос."));
            else warn(p, importText("Сверьте с PDF число полос, знаки усиления, Q и предусиление."));
            [result addObject:dictionary(p)];
        } catch (const std::exception &e) {
            fail(importText("Страница ") + index + ". " + e.what());
        }
    }
    return result;
}
} // namespace

NSArray<NSDictionary *> *HEQParseText(NSString *text, NSError **error) {
    try { return parseText(text, OT(@"Импорт из текста")); }
    catch (const std::exception &e) { report(error, ns(e.what())); return nil; }
}

NSArray<NSDictionary *> *HEQImport(NSURL *url, NSError **error) {
    @try {
        try {
            if (!url.isFileURL) fail(importText("Выберите локальный файл."));
            NSNumber *size = nil;
            if (![url getResourceValue:&size forKey:NSURLFileSizeKey error:error]) return nil;
            if (size.unsignedLongLongValue > maxBytes) fail(importText("Файл больше 32 МБ."));
            NSData *data = [NSData dataWithContentsOfURL:url options:NSDataReadingMappedIfSafe error:error];
            if (!data) return nil;
            if (!data.length || data.length > maxBytes) fail(importText("Пустой или слишком большой файл."));
            NSString *name = url.lastPathComponent.stringByDeletingPathExtension;
            if ([url.pathExtension.lowercaseString isEqualToString:@"pdf"] ||
                (data.length >= 5 && !memcmp(data.bytes, "%PDF-", 5))) return pdf(data, name);
            NSString *text = [[NSString alloc] initWithData:data encoding:NSUTF8StringEncoding];
            const auto bytes = static_cast<const unsigned char *>(data.bytes);
            if (!text && data.length >= 2 && ((bytes[0] == 0xfe && bytes[1] == 0xff) ||
                                              (bytes[0] == 0xff && bytes[1] == 0xfe)))
                text = [[NSString alloc] initWithData:data encoding:NSUTF16StringEncoding];
            if (!text) fail(importText("Сохраните текстовый файл в UTF-8 или UTF-16 с BOM."));
            return parseText(text, name);
        } catch (const std::exception &e) { report(error, ns(e.what())); return nil; }
    } @catch (NSException *e) {
        report(error, [NSString stringWithFormat:OT(@"Не удалось прочитать файл. %@"), e.reason ?: @""]);
        return nil;
    }
}

NSString *HEQExportAPO(NSDictionary *profile, NSError **error) {
    try { return ns(exportAPO(fromJSON(profile))); }
    catch (const std::exception &e) { report(error, ns(e.what())); return nil; }
}
