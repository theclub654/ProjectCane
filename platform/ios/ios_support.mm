// iOS app folders and Files-app document picker. See ios_support.h.
//
// SDL2 runs the game loop on the main thread and pumps the UIKit run loop from
// SDL_PumpEvents, so presenting a view controller from here works and the
// picker delegate fires while the game keeps polling events.

#import <Foundation/Foundation.h>
#import <UIKit/UIKit.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

#include "ios_support.h"

#include <cstdio>
#include <functional>
#include <mutex>
#include <string>
#include <system_error>

namespace
{
std::mutex g_mutex;
cane::ios::PickState g_state;

NSString* ToNS(const std::filesystem::path& path)
{
    return [NSString stringWithUTF8String:path.string().c_str()];
}

std::filesystem::path EnsureDirectory(const std::filesystem::path& path)
{
    std::error_code error;
    std::filesystem::create_directories(path, error);
    return path;
}

void SetState(const std::function<void(cane::ios::PickState&)>& update)
{
    std::lock_guard<std::mutex> lock(g_mutex);
    update(g_state);
}

void Finish(const std::string& status, const std::string& error,
    const std::filesystem::path& result, bool cancelled)
{
    SetState([&](cane::ios::PickState& state)
    {
        state.active = false;
        state.done = true;
        state.cancelled = cancelled;
        state.progress = -1.0;
        state.status = status;
        state.error = error;
        state.result = result;
    });
}

UIViewController* TopViewController()
{
    UIWindow* window = nil;
    for (UIScene* scene in UIApplication.sharedApplication.connectedScenes)
    {
        if (![scene isKindOfClass:UIWindowScene.class])
            continue;
        UIWindowScene* windowScene = (UIWindowScene*)scene;
        for (UIWindow* candidate in windowScene.windows)
        {
            if (candidate.isKeyWindow)
            {
                window = candidate;
                break;
            }
        }
        if (window != nil)
            break;
    }
    if (window == nil)
        window = UIApplication.sharedApplication.windows.firstObject;

    UIViewController* controller = window.rootViewController;
    while (controller.presentedViewController != nil)
        controller = controller.presentedViewController;
    return controller;
}

// Moves a picked file (already a private copy made by the system) into Discs/.
void ImportDiscImage(NSURL* source)
{
    NSFileManager* fileManager = NSFileManager.defaultManager;
    const std::filesystem::path discs = cane::ios::DiscsDirectory();
    NSURL* destination = [NSURL fileURLWithPath:ToNS(discs / source.lastPathComponent.UTF8String)];

    const BOOL scoped = [source startAccessingSecurityScopedResource];
    [fileManager removeItemAtURL:destination error:nil];
    NSError* error = nil;
    BOOL ok = [fileManager moveItemAtURL:source toURL:destination error:&error];
    if (!ok)
    {
        error = nil;
        ok = [fileManager copyItemAtURL:source toURL:destination error:&error];
    }
    if (scoped)
        [source stopAccessingSecurityScopedResource];

    if (!ok)
    {
        Finish("", std::string("Could not save the disc image: ") +
            (error.localizedDescription.UTF8String ?: "unknown error"), {}, false);
        return;
    }

    const std::string name = source.lastPathComponent.UTF8String;
    Finish("Added " + name + " to the Discs folder.", "", discs / name, false);
}

// Finds the folder holding extraction_manifest.json: the picked folder itself or
// one level below it (people often pick the parent of the extraction output).
NSURL* FindExtractionRoot(NSURL* picked)
{
    NSFileManager* fileManager = NSFileManager.defaultManager;
    NSURL* direct = [picked URLByAppendingPathComponent:@"extraction_manifest.json"];
    if ([fileManager fileExistsAtPath:direct.path])
        return picked;

    NSArray<NSURL*>* children = [fileManager contentsOfDirectoryAtURL:picked
        includingPropertiesForKeys:@[NSURLIsDirectoryKey] options:0 error:nil];
    for (NSURL* child in children)
    {
        NSNumber* isDirectory = nil;
        [child getResourceValue:&isDirectory forKey:NSURLIsDirectoryKey error:nil];
        if (!isDirectory.boolValue)
            continue;
        if ([fileManager fileExistsAtPath:[child URLByAppendingPathComponent:@"extraction_manifest.json"].path])
            return child;
    }
    return nil;
}

// Copies an extracted game folder into GameData/ on a background queue so the
// UI keeps running. Progress is reported by file count.
void ImportExtractedFolder(NSURL* picked)
{
    SetState([](cane::ios::PickState& state)
    {
        state.active = true;
        state.progress = 0.0;
        state.status = "Preparing to copy...";
    });

    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
        const BOOL scoped = [picked startAccessingSecurityScopedResource];
        NSFileManager* fileManager = [[NSFileManager alloc] init];

        NSURL* root = FindExtractionRoot(picked);
        if (root == nil)
        {
            if (scoped)
                [picked stopAccessingSecurityScopedResource];
            Finish("", "That folder does not contain extraction_manifest.json. Pick the folder "
                "the File Extractor created (it holds Worlds, Cutscenes and the manifest).",
                {}, false);
            return;
        }
        root = [root URLByResolvingSymlinksInPath];
        const NSUInteger rootLength = root.path.length;

        // Pass 1: count files so progress is meaningful.
        NSUInteger total = 0;
        NSDirectoryEnumerator* counter = [fileManager enumeratorAtURL:root
            includingPropertiesForKeys:@[NSURLIsDirectoryKey] options:0 errorHandler:nil];
        for (NSURL* item in counter)
        {
            NSNumber* isDirectory = nil;
            [item getResourceValue:&isDirectory forKey:NSURLIsDirectoryKey error:nil];
            if (!isDirectory.boolValue)
                ++total;
        }

        const std::filesystem::path dataRoot = cane::ios::GameDataDirectory();
        NSURL* destinationRoot = [NSURL fileURLWithPath:ToNS(dataRoot)];

        NSUInteger copied = 0;
        std::string failure;
        NSDirectoryEnumerator* walker = [fileManager enumeratorAtURL:root
            includingPropertiesForKeys:@[NSURLIsDirectoryKey] options:0 errorHandler:nil];
        for (NSURL* item in walker)
        {
            NSString* relative = [item.path substringFromIndex:MIN(rootLength + 1, item.path.length)];
            NSURL* destination = [destinationRoot URLByAppendingPathComponent:relative];
            NSNumber* isDirectory = nil;
            [item getResourceValue:&isDirectory forKey:NSURLIsDirectoryKey error:nil];

            NSError* error = nil;
            if (isDirectory.boolValue)
            {
                [fileManager createDirectoryAtURL:destination withIntermediateDirectories:YES
                    attributes:nil error:nil];
                continue;
            }

            [fileManager createDirectoryAtURL:[destination URLByDeletingLastPathComponent]
                withIntermediateDirectories:YES attributes:nil error:nil];
            [fileManager removeItemAtURL:destination error:nil];
            if (![fileManager copyItemAtURL:item toURL:destination error:&error])
            {
                failure = std::string("Copy failed for ") + relative.UTF8String + ": " +
                    (error.localizedDescription.UTF8String ?: "unknown error");
                break;
            }

            ++copied;
            if (copied % 8 == 0 || copied == total)
            {
                const double progress = total > 0 ? static_cast<double>(copied) / total : 0.0;
                const std::string status = "Copying game data: " + std::to_string(copied) +
                    " of " + std::to_string(total) + " files";
                SetState([&](cane::ios::PickState& state)
                {
                    state.progress = progress;
                    state.status = status;
                });
            }
        }

        if (scoped)
            [picked stopAccessingSecurityScopedResource];

        if (!failure.empty())
        {
            Finish("", failure, {}, false);
            return;
        }
        cane::ios::ExcludeFromBackup(dataRoot);
        Finish("Copied " + std::to_string(copied) + " files into GameData.", "", dataRoot, false);
    });
}
}

@interface CanePickerDelegate : NSObject <UIDocumentPickerDelegate>
@property(nonatomic) cane::ios::PickKind kind;
@end

@implementation CanePickerDelegate
- (void)documentPicker:(UIDocumentPickerViewController*)controller
    didPickDocumentsAtURLs:(NSArray<NSURL*>*)urls
{
    NSURL* url = urls.firstObject;
    if (url == nil)
    {
        Finish("", "", {}, true);
        return;
    }
    if (self.kind == cane::ios::PickKind::DiscImage)
        ImportDiscImage(url);
    else
        ImportExtractedFolder(url);
}

- (void)documentPickerWasCancelled:(UIDocumentPickerViewController*)controller
{
    Finish("", "", {}, true);
}
@end

namespace
{
CanePickerDelegate* g_delegate = nil; // UIKit keeps only a weak reference
}

namespace cane::ios
{
std::filesystem::path DocumentsDirectory()
{
    @autoreleasepool
    {
        NSArray<NSString*>* directories =
            NSSearchPathForDirectoriesInDomains(NSDocumentDirectory, NSUserDomainMask, YES);
        if (directories.count == 0)
            return std::filesystem::current_path();
        return std::filesystem::path(directories[0].UTF8String);
    }
}

std::filesystem::path GameDataDirectory()
{
    const std::filesystem::path path = EnsureDirectory(DocumentsDirectory() / "GameData");
    return path;
}

std::filesystem::path DiscsDirectory()
{
    const std::filesystem::path path = EnsureDirectory(DocumentsDirectory() / "Discs");
    ExcludeFromBackup(path);
    return path;
}

void ExcludeFromBackup(const std::filesystem::path& path)
{
    @autoreleasepool
    {
        NSURL* url = [NSURL fileURLWithPath:ToNS(path)];
        [url setResourceValue:@YES forKey:NSURLIsExcludedFromBackupKey error:nil];
    }
}

bool BeginPick(PickKind kind)
{
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        if (g_state.active)
            return false;
        g_state = {};
        g_state.active = true;
        g_state.status = "Waiting for the Files picker...";
    }

    dispatch_async(dispatch_get_main_queue(), ^{
        UIViewController* top = TopViewController();
        if (top == nil)
        {
            Finish("", "The Files picker could not be shown (no active window).", {}, false);
            return;
        }

        // Disc images are copied by the system into the app first (asCopy:YES), then
        // moved into Discs/. Folders cannot be copied that way, so they are read in
        // place through security-scoped access and copied by ImportExtractedFolder.
        const bool wantsFolder = kind == PickKind::ExtractedFolder;
        NSArray<UTType*>* types = wantsFolder ? @[UTTypeFolder] : @[UTTypeData];
        UIDocumentPickerViewController* picker =
            [[UIDocumentPickerViewController alloc] initForOpeningContentTypes:types asCopy:!wantsFolder];
        picker.allowsMultipleSelection = NO;

        g_delegate = [[CanePickerDelegate alloc] init];
        g_delegate.kind = kind;
        picker.delegate = g_delegate;
        [top presentViewController:picker animated:YES completion:nil];
    });
    return true;
}

PickState PollPick()
{
    std::lock_guard<std::mutex> lock(g_mutex);
    return g_state;
}

void AckPick()
{
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!g_state.active)
        g_state = {};
}

void DumpAndFixWindows(const char* tag)
{
    dispatch_block_t work = ^{
        @autoreleasepool
        {
            std::printf("[windows] %s\n", tag);
            NSMutableArray<UIWindow*>* all = [NSMutableArray array];
            for (UIScene* scene in UIApplication.sharedApplication.connectedScenes)
                if ([scene isKindOfClass:UIWindowScene.class])
                    [all addObjectsFromArray:((UIWindowScene*)scene).windows];
            for (UIWindow* w in UIApplication.sharedApplication.windows)
                if (![all containsObject:w])
                    [all addObject:w];
            std::printf("[windows] scenes=%lu windows=%lu\n",
                (unsigned long)UIApplication.sharedApplication.connectedScenes.count,
                (unsigned long)all.count);
            for (UIWindow* w in all)
            {
                NSString* root = w.rootViewController != nil ?
                    NSStringFromClass(w.rootViewController.class) : @"(none)";
                std::printf("[windows]  %s hidden=%d alpha=%.2f level=%.0f key=%d frame=%.0fx%.0f root=%s\n",
                    NSStringFromClass(w.class).UTF8String, w.hidden, w.alpha, w.windowLevel,
                    w.isKeyWindow, w.frame.size.width, w.frame.size.height, root.UTF8String);
                const bool isSdl = [root hasPrefix:@"SDL"];
                if (!isSdl && !w.hidden)
                {
                    std::printf("[windows]  hiding non-SDL window\n");
                    w.hidden = YES;
                }
            }
        }
    };
    if ([NSThread isMainThread])
        work();
    else
        dispatch_sync(dispatch_get_main_queue(), work);
}

void SetIdleTimerDisabled(bool disabled)
{
    dispatch_async(dispatch_get_main_queue(), ^{
        UIApplication.sharedApplication.idleTimerDisabled = disabled ? YES : NO;
    });
}
}
