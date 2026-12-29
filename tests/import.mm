#import "../src/profiles/Import.mm"
#include <cassert>
#include <cstdio>

// Two real PDF pages with a small, synthetic, deliberately out-of-order
// text layer. This exercises PDFKit geometry without distributing any presets.
static void checkPDF() {
    NSString *content = @"BT /F1 10 Tf 20 210 Td (EQ setting for Example) Tj ET\n"
        @"BT /F1 10 Tf 280 150 Td (0.71) Tj ET\n"
        @"BT /F1 10 Tf 20 150 Td (Band 1 LOW_SHELF 105 Hz 5.5 dB) Tj ET\n"
        @"BT /F1 10 Tf 20 170 Td (Filter Type Frequency Gain) Tj ET\n"
        @"BT /F1 10 Tf 260 170 Td (Q-Factor) Tj ET\n"
        @"BT /F1 10 Tf 330 170 Td (BW) Tj ET\n"
        @"BT /F1 10 Tf 330 150 Td (1.89) Tj ET\n"
        @"BT /F1 10 Tf 415 170 Td (-5.5 dB) Tj ET\n"
        @"BT /F1 10 Tf 20 190 Td (Filter Settings) Tj ET\n"
        @"BT /F1 10 Tf 400 190 Td (Preamp gain:) Tj ET\n"
        @"BT /F1 10 Tf 330 130 Td (1,27) Tj ET\n"
        @"BT /F1 10 Tf 280 130 Td (1,1) Tj ET\n"
        @"BT /F1 10 Tf 20 130 Td (Band 2) Tj ET\n"
        @"BT /F1 10 Tf 160 130 Td (3370 Hz) Tj ET\n"
        @"BT /F1 10 Tf 90 130 Td (PEAK) Tj ET\n"
        @"BT /F1 10 Tf 215 130 Td (-3,9 dB) Tj ET\n";
    NSString *page = @"<< /Type /Page /Parent 2 0 R /MediaBox [0 0 500 250] "
        @"/Contents 6 0 R /Resources << /Font << /F1 5 0 R >> >> >>";
    NSArray *objects = @[@"<< /Type /Catalog /Pages 2 0 R >>",
        @"<< /Type /Pages /Kids [3 0 R 4 0 R] /Count 2 >>", page, page,
        @"<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica >>",
        [NSString stringWithFormat:@"<< /Length %lu >>\nstream\n%@endstream", (unsigned long)content.length, content]];
    NSMutableString *document = [NSMutableString stringWithString:@"%PDF-1.4\n"];
    NSMutableString *xref = [NSMutableString stringWithString:@"xref\n0 7\n0000000000 65535 f \n"];
    int n = 1;
    for (NSString *obj in objects) {
        [xref appendFormat:@"%010lu 00000 n \n", (unsigned long)document.length];
        [document appendFormat:@"%d 0 obj\n%@\nendobj\n", n++, obj];
    }
    [document appendFormat:@"%@trailer\n<< /Size 7 /Root 1 0 R >>\nstartxref\n%lu\n%%%%EOF\n",
        xref, (unsigned long)document.length];
    auto path = [NSTemporaryDirectory() stringByAppendingPathComponent:
        [NSUUID.UUID.UUIDString stringByAppendingPathExtension:@"pdf"]];
    auto url = [NSURL fileURLWithPath:path];
    NSError *err = nil;
    assert([document writeToURL:url atomically:YES encoding:NSASCIIStringEncoding error:&err]);
    // Catch geometry regressions even when Vision could recover the page.
    // Only inspect this synthetic fixture, never documents passed by the user.
    PDFDocument *doc = [[PDFDocument alloc] initWithURL:url];
    PDFPage *first = [doc pageAtIndex:0];
    const auto ordered = pageText(first);
    try {
        const auto profile = table(ordered);
        assert(profile.bands.size() == 2 && profile.bands[0].hz == 105);
        assert(profile.bands[0].db == 5.5 && profile.bands[0].type == 1);
        assert(profile.bands[1].hz == 3370 && profile.bands[1].type == 0);
        assert(profile.bands[1].db == -3.9 && profile.bands[1].q == 1.1);
    } catch (const std::exception &e) {
        fprintf(stderr, "PDFKit fixture (%lu characters):\n%s\nReconstructed table:\n%s\n%s\n",
            (unsigned long)first.numberOfCharacters, first.string.UTF8String, ordered.c_str(), e.what());
        [NSFileManager.defaultManager removeItemAtURL:url error:nil];
        throw;
    }
    auto profiles = HEQImport(url, &err);
    [NSFileManager.defaultManager removeItemAtURL:url error:nil];
    if (!profiles) fprintf(stderr, "%s\n", err.localizedDescription.UTF8String);
    assert(profiles.count == 2);
    for (NSDictionary *p in profiles) {
        assert([p[@"preamp"] doubleValue] == -5.5 && [p[@"bands"] count] == 2);
        assert(![p[@"warning"] containsString:@"Vision"]);
        assert([p[@"bands"][0][@"q"] doubleValue] == 0.71);
    }
}

// Optional arguments are local oratory1990 PDFs. No network or installation.
int main(int argc, const char **argv) {
    @autoreleasepool {
        checkPDF();
        NSError *err = nil;
        NSArray *a = HEQParseText(@"{\"name\":\"Flat\", \"preamp\":0,\"bands\":[]}", &err);
        assert(a.count == 1 && !err && ![a[0][@"bands"] count]);
        assert(!HEQParseText(@"{\"name\":\"Bad\",\"preamp\":false,\"bands\":[]}", &err) && err);
        err = nil;
        NSString *apo = @"Preamp: -3,0 dB\nFilter 1: ON PK Fc 300 Hz Gain 3 dB Q 1";
        NSDictionary *p = HEQParseText(apo, &err).firstObject;
        assert(p && !err && [p[@"bands"] count] == 1);
        NSString *encoded = HEQExportAPO(p, &err);
        assert(encoded && !err && [HEQParseText(encoded, &err).firstObject isEqual:p]);
        for (int i = 1; i < argc; ++i) {
            auto url = [NSURL fileURLWithPath:[NSString stringWithUTF8String:argv[i]]];
            auto pages = HEQImport(url, &err);
            if (!pages) fprintf(stderr, "%s\n", err.localizedDescription.UTF8String);
            assert(pages.count);
            for (NSDictionary *page in pages) {
                assert([page[@"bands"] count]);
                printf("%s\n", HEQExportAPO(page, &err).UTF8String);
            }
        }
    }
}
