// What Grok knows from one conversation to the next. Each conversation with xAI starts from nothing, so:
//  - notes: lasting facts the user tells Grok to keep ("I live in Dallas", "my dog is called Rex"), saved with the
//    remember tool and given to Grok at the start of every conversation;
//  - the last conversation: a transcript of the previous conversation, read only when the user asks to continue it.
// Both are kept in the flash file system (LittleFS on the "spiffs" partition), on this device only.
#pragma once

#include <Arduino.h>

namespace memory {

void begin();  // mounts the file system (formats it on first use) and loads the notes

// For Grok's instructions: the saved notes, and how to use the memory tools.
String instructions();
// The tools, as JSON function definitions without the surrounding brackets (joined into assistant::functionsJson).
String functionsJson();
// Runs remember / forget / recall_last_conversation; false if name is none of them.
bool call(const String& name, const String& args, String& result);

// The conversation as it happens, from the grok task: who is "User" or "Grok".
void heard(const char* who, const char* text);
// The conversation is over: if the user said anything, it becomes the last conversation.
void conversationEnded();

void eraseAll();  // notes and the last conversation (from the settings page)

// The file system for other modules (the spoken notices' clips): mounted, and memory's lock held, while one of these
// lives. Don't call the functions above meanwhile.
struct Files {
    Files();
    ~Files();
    bool ok;  // mounted
};

}  // namespace memory
